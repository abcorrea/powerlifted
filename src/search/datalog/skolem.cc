#include "skolem.h"

#include "../action.h"
#include "../options.h"
#include "../task.h"

using namespace std;

namespace datalog {

bool Skolem::initialized = false;
int Skolem::max_depth = 0;
int Skolem::num_placeholders = 0;
vector<char> Skolem::schema_uses_parameters;
std::vector<std::vector<char>> Skolem::irrelevant_parameter;
bool Skolem::any_uses_parameters = false;
vector<Skolem::Constant> Skolem::constants;
unordered_map<long long, int> Skolem::placeholder_of;
unordered_map<GroundAtom, int, TupleHash> Skolem::interned;

static long long key_of(int schema, int fresh_var) {
    return (static_cast<long long>(schema) << 32) | static_cast<unsigned>(fresh_var);
}

void Skolem::initialize(const Task &task) {
    if (initialized) return;
    initialized = true;
    max_depth = Options::param_int("w1_skolem_depth", 1);
    const string scope = Options::param("w1_skolem_scope", "static");
    if (scope != "all" && scope != "static") {
        cerr << "Invalid value for --param w1_skolem_scope: " << scope << endl;
        exit(-1);
    }
    schema_uses_parameters.assign(task.get_action_schemas().size(), 0);
    for (const ActionSchema &schema : task.get_action_schemas()) {
        for (const FreshVariable &v : schema.get_fresh_variables()) {
            int id = BASE + int(constants.size());
            placeholder_of.emplace(key_of(schema.get_index(), v.get_index()), id);
            constants.push_back(Constant{schema.get_index(), v.get_index(), id, INF_DEPTH, {}});
        }
    }
    num_placeholders = int(constants.size());
    int num_dependent = 0;
    for (const ActionSchema &schema : task.get_action_schemas()) {
        if (max_depth <= 0 || schema.get_fresh_variables().empty() ||
            schema.get_parameters().empty())
            continue;
        bool bounded = true;
        if (scope == "static") {
            vector<bool> in_static(schema.get_parameters().size(), false);
            for (const Atom &p : schema.get_precondition()) {
                if (p.is_negated() ||
                    !task.predicates[p.get_predicate_symbol_idx()].isStaticPredicate())
                    continue;
                for (const Argument &a : p.get_arguments()) {
                    if (!a.is_constant()) in_static[a.get_index()] = true;
                }
            }
            for (bool b : in_static) bounded = bounded && b;
        }
        if (bounded) {
            schema_uses_parameters[schema.get_index()] = 1;
            any_uses_parameters = true;
            ++num_dependent;
        }
    }
    if (any_uses_parameters && Options::param_bool("p2-skolem-mask")) {
        irrelevant_parameter.resize(task.get_action_schemas().size());
        for (const ActionSchema &schema : task.get_action_schemas()) {
            vector<char> irrelevant(schema.get_parameters().size(), 1);
            for (const Atom &p : schema.get_precondition()) {
                if (!p.is_negated() && p.get_arguments().size() == 1 &&
                    task.predicates[p.get_predicate_symbol_idx()].isStaticPredicate())
                    continue;
                for (const Argument &a : p.get_arguments())
                    if (!a.is_constant()) irrelevant[a.get_index()] = 0;
            }
            for (const Atom &e : schema.get_effects())
                for (const Argument &a : e.get_arguments())
                    if (!a.is_constant() && a.get_index() < int(irrelevant.size()))
                        irrelevant[a.get_index()] = 0;
            irrelevant_parameter[schema.get_index()] = irrelevant;
        }
    }
    if (num_placeholders > 0) {
        cout << "Object creation in the delete relaxation: " << num_placeholders
             << " generic Skolem constants, Skolem term depth " << max_depth
             << " (scope " << scope << ": " << num_dependent
             << " schemas with parameter-dependent terms)" << endl;
    }
}

int Skolem::placeholder(int schema, int fresh_var) {
    return placeholder_of.at(key_of(schema, fresh_var));
}

string Skolem::name(int object, const Task &task) {
    if (!is_skolem(object)) {
        if (object < int(task.objects.size())) return task.get_object_name(object);
        return "@NEW-OBJ-" + to_string(object);
    }
    const Constant &c = constants[object - BASE];
    const ActionSchema &schema = task.get_action_schema_by_index(c.schema);
    string s = "@sk-" + schema.get_name() + "#" + to_string(c.schema) + "." + to_string(c.fresh_var);
    if (object >= BASE + num_placeholders) {
        s += "[";
        for (size_t i = 0; i < c.arguments.size(); ++i) {
            if (i) s += ",";
            s += c.arguments[i] < 0 ? "_" : name(c.arguments[i], task);
        }
        s += "]";
    }
    return s;
}

int Skolem::resolve(int object, const LiftedOperatorId &op) {
    const Constant &c = constants[object - BASE];
    if (c.schema != op.get_index()) return -1;
    if (object >= BASE + num_placeholders) {
        const vector<int> &inst = op.get_instantiation();
        if (inst.size() != c.arguments.size()) return -1;
        for (size_t i = 0; i < inst.size(); ++i) {
            if (c.arguments[i] >= 0 && inst[i] != c.arguments[i]) return -1;
        }
    }
    return op.get_fresh_var_instantiation(c.fresh_var);
}

bool Skolem::achieves_useful_atom(const Task &task,
                                  const DBState &successor,
                                  const LiftedOperatorId &op,
                                  const vector<vector<GroundAtom>> &useful_atoms) {
    if (!active()) return false;
    if (task.get_action_schema_by_index(op.get_index()).get_fresh_variables().empty())
        return false;
    GroundAtom real;
    for (size_t pred = 0; pred < useful_atoms.size(); ++pred) {
        if (task.predicates[pred].isStaticPredicate()) continue;
        const auto &tuples = successor.get_tuples_of_relation(pred);
        for (const GroundAtom &atom : useful_atoms[pred]) {
            bool has_skolem = false;
            bool resolved = true;
            real.clear();
            for (int o : atom) {
                if (is_skolem(o)) {
                    has_skolem = true;
                    o = resolve(o, op);
                    if (o < 0) {
                        resolved = false;
                        break;
                    }
                }
                real.push_back(o);
            }
            if (has_skolem && resolved && tuples.count(real) > 0) return true;
        }
    }
    return false;
}

bool Skolem::matches(const GroundAtom &pattern, const GroundAtom &tuple,
                     int num_initial_objects) {
    if (pattern.size() != tuple.size()) return false;
    for (size_t i = 0; i < pattern.size(); ++i) {
        if (is_skolem(pattern[i])) {
            if (tuple[i] < num_initial_objects) return false;
        }
        else if (pattern[i] != tuple[i]) {
            return false;
        }
    }
    return true;
}

}
