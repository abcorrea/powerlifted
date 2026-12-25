#include "skolem.h"

#include "../action.h"
#include "../axiom.h"
#include "../options.h"
#include "../task.h"

using namespace std;

namespace datalog {

bool Skolem::initialized = false;
int Skolem::max_depth = 0;
int Skolem::num_placeholders = 0;
vector<char> Skolem::schema_uses_parameters;
vector<char> Skolem::placeholder_terms;
vector<vector<char>> Skolem::placeholder_mask;
vector<char> Skolem::placeholder_exact;
vector<char> Skolem::schema_keeps_action;
bool Skolem::restricted = false;
bool Skolem::chase_options = false;
bool Skolem::any_uses_parameters = false;
vector<Skolem::Constant> Skolem::constants;
unordered_map<long long, int> Skolem::placeholder_of;
unordered_map<GroundAtom, int, TupleHash> Skolem::interned;

static long long key_of(int schema, int fresh_var) {
    return (static_cast<long long>(schema) << 32) | static_cast<unsigned>(fresh_var);
}

namespace {
/*
 * Joint acyclicity (Kroetzsch & Rudolph 2011) of the existential rules that
 * the delete relaxation consists of: one rule per schema (body = positive
 * preconditions, head = add effects, existential variables = fresh
 * variables) and one per axiom. Positions are (predicate, argument index).
 *
 * Mov(y) is the least set of positions that contains the head positions of
 * the fresh variable y and, for every rule and universal variable x whose
 * body occurrences all lie in Mov(y), the head positions of x: the
 * positions that objects created for y can reach. There is an edge y -> y'
 * iff an argument x of the Skolem term of y' has all its body occurrences in
 * Mov(y), i.e., objects of y can occur inside terms of y'. Fresh variables
 * that are neither on a cycle of this graph nor reachable from one have
 * finitely many terms over any finite state (nesting depth <= rank + 1).
 *
 * With frontier terms (chase-frontier=1) this is exactly joint acyclicity,
 * the termination test of the semi-oblivious chase. With terms over all
 * parameters, 'term_argument' contains every parameter, which is the
 * corresponding test for the oblivious chase ("rich" variant).
 *
 * A variable without a positive body occurrence is treated as if all its
 * occurrences were in Mov(y) (it is unconstrained in the Datalog program).
 * Negated literals and (in)equalities are not part of the program.
 */
struct ChaseAnalysis {
    struct Variable {
        vector<int> body;   // positions in positive body atoms
        vector<int> head;   // positions in positive head atoms
    };
    vector<int> offset;                    // predicate -> first position id
    int num_positions = 0;
    vector<vector<Variable>> rule_vars;    // schemas first, then axioms
    // Per placeholder (index = placeholder - BASE):
    vector<vector<int>> fresh_head;        // head positions of the fresh variable
    vector<vector<char>> movable;          // Mov(y)
    vector<char> cyclic;
    vector<int> rank;

    int position(int predicate, int argument) const { return offset[predicate] + argument; }

    bool all_in(const vector<int> &positions, const vector<char> &set) const {
        for (int p : positions)
            if (!set[p]) return false;
        return true;
    }

    void compute(const Task &task,
                 const vector<int> &schema_of_placeholder,
                 const vector<vector<char>> &term_argument) {
        const int n = int(fresh_head.size());
        movable.assign(n, vector<char>(num_positions, 0));
        for (int y = 0; y < n; ++y) {
            vector<char> &mov = movable[y];
            for (int p : fresh_head[y]) mov[p] = 1;
            bool changed = true;
            while (changed) {
                changed = false;
                for (const auto &vars : rule_vars) {
                    for (const Variable &x : vars) {
                        if (x.head.empty() || !all_in(x.body, mov)) continue;
                        for (int p : x.head) {
                            if (!mov[p]) {
                                mov[p] = 1;
                                changed = true;
                            }
                        }
                    }
                }
            }
        }
        // reach[y][z]: objects of y can occur (possibly nested) in terms of z.
        vector<vector<char>> reach(n, vector<char>(n, 0));
        for (int y = 0; y < n; ++y) {
            for (int z = 0; z < n; ++z) {
                const auto &vars = rule_vars[schema_of_placeholder[z]];
                for (size_t x = 0; x < vars.size(); ++x) {
                    if (term_argument[z][x] && all_in(vars[x].body, movable[y]))
                        reach[y][z] = 1;
                }
            }
        }
        vector<vector<char>> direct = reach;
        for (int k = 0; k < n; ++k)
            for (int i = 0; i < n; ++i)
                if (reach[i][k])
                    for (int j = 0; j < n; ++j)
                        if (reach[k][j]) reach[i][j] = 1;
        cyclic.assign(n, 0);
        for (int y = 0; y < n; ++y) {
            if (reach[y][y]) cyclic[y] = 1;
            for (int z = 0; z < n; ++z)
                if (reach[z][z] && reach[z][y]) cyclic[y] = 1;
        }
        // Longest path into each acyclic variable (the graph restricted to
        // them is a DAG; n rounds of relaxation suffice).
        rank.assign(n, 0);
        for (int round = 0; round < n; ++round)
            for (int y = 0; y < n; ++y)
                for (int z = 0; z < n; ++z)
                    if (direct[y][z] && !cyclic[y] && !cyclic[z])
                        rank[z] = max(rank[z], rank[y] + 1);
        (void) task;
    }
};
}

void Skolem::initialize(const Task &task) {
    if (initialized) return;
    initialized = true;
    max_depth = Options::param_int("w1_skolem_depth", 1);
    string scope = Options::param("w1_skolem_scope", "static");
    if (scope != "all" && scope != "static") {
        cerr << "Invalid value for --param w1_skolem_scope: " << scope << endl;
        exit(-1);
    }
    // --param chase-scope=acyclic: exact terms where the acyclicity test
    // allows it, the w1_skolem_scope/w1_skolem_depth policy elsewhere.
    // static/all are accepted as synonyms of w1_skolem_scope.
    const string chase_scope = Options::param("chase-scope", "");
    if (!chase_scope.empty() && chase_scope != "acyclic" && chase_scope != "all" &&
        chase_scope != "static") {
        cerr << "Invalid value for --param chase-scope: " << chase_scope << endl;
        exit(-1);
    }
    const bool acyclic_scope = chase_scope == "acyclic";
    if (chase_scope == "all" || chase_scope == "static") scope = chase_scope;
    const bool frontier_terms = Options::param_bool("chase-frontier");
    restricted = Options::param_bool("chase-restricted");
    const bool report = acyclic_scope || Options::param_bool("chase-report");

    const size_t num_schemas = task.get_action_schemas().size();
    schema_uses_parameters.assign(num_schemas, 0);
    vector<int> schema_of_placeholder;
    for (const ActionSchema &schema : task.get_action_schemas()) {
        for (const FreshVariable &v : schema.get_fresh_variables()) {
            int id = BASE + int(constants.size());
            placeholder_of.emplace(key_of(schema.get_index(), v.get_index()), id);
            constants.push_back(Constant{schema.get_index(), v.get_index(), id, INF_DEPTH, {}});
            schema_of_placeholder.push_back(schema.get_index());
        }
    }
    num_placeholders = int(constants.size());
    placeholder_terms.assign(num_placeholders, 0);
    placeholder_exact.assign(num_placeholders, 0);
    placeholder_mask.assign(num_placeholders, {});
    if (num_placeholders == 0) return;

    /*
     * Head pieces and frontiers. Two fresh variables of a schema belong to
     * the same piece iff they are connected through add effects that
     * mention both. The frontier of a piece consists of the parameters that
     * occur in an add effect mentioning one of its fresh variables: the
     * atoms that describe the created object(s) depend on nothing else, so
     * two instantiations that agree on the frontier create objects with
     * isomorphic birth atoms.
     */
    vector<vector<char>> frontier(num_placeholders);
    for (const ActionSchema &schema : task.get_action_schemas()) {
        const auto &fresh = schema.get_fresh_variables();
        if (fresh.empty()) continue;
        const int s = schema.get_index();
        const size_t num_params = schema.get_parameters().size();
        vector<int> piece(fresh.size());
        for (size_t i = 0; i < fresh.size(); ++i) piece[i] = int(i);
        auto local = [&](int fresh_index) {
            for (size_t i = 0; i < fresh.size(); ++i)
                if (fresh[i].get_index() == fresh_index) return int(i);
            return -1;
        };
        auto find = [&](int i) {
            while (piece[i] != i) i = piece[i];
            return i;
        };
        for (const Atom &e : schema.get_effects()) {
            if (e.is_negated()) continue;
            int first = -1;
            for (const Argument &a : e.get_arguments()) {
                if (!a.is_fresh_var()) continue;
                int v = local(a.get_index());
                if (first < 0) first = v;
                else piece[find(v)] = find(first);
            }
        }
        vector<vector<char>> piece_frontier(fresh.size(), vector<char>(num_params, 0));
        for (const Atom &e : schema.get_effects()) {
            if (e.is_negated()) continue;
            int root = -1;
            for (const Argument &a : e.get_arguments())
                if (a.is_fresh_var()) root = find(local(a.get_index()));
            if (root < 0) continue;
            for (const Argument &a : e.get_arguments())
                if (!a.is_constant() && !a.is_fresh_var())
                    piece_frontier[root][a.get_index()] = 1;
        }
        for (size_t i = 0; i < fresh.size(); ++i)
            frontier[placeholder(s, fresh[i].get_index()) - BASE] = piece_frontier[find(int(i))];
    }
    // Arguments of the term of each fresh variable, before p2-skolem-mask.
    vector<vector<char>> term_argument(num_placeholders);
    for (int y = 0; y < num_placeholders; ++y) {
        if (frontier_terms) term_argument[y] = frontier[y];
        else term_argument[y].assign(frontier[y].size(), 1);
    }

    ChaseAnalysis chase;
    if (report) {
        chase.offset.resize(task.predicates.size());
        for (size_t p = 0; p < task.predicates.size(); ++p) {
            chase.offset[p] = chase.num_positions;
            chase.num_positions += task.predicates[p].getArity();
        }
        chase.fresh_head.resize(num_placeholders);
        for (const ActionSchema &schema : task.get_action_schemas()) {
            vector<ChaseAnalysis::Variable> vars(schema.get_parameters().size());
            for (const Atom &p : schema.get_precondition()) {
                if (p.is_negated()) continue;
                int i = 0;
                for (const Argument &a : p.get_arguments()) {
                    if (!a.is_constant())
                        vars[a.get_index()].body.push_back(
                            chase.position(p.get_predicate_symbol_idx(), i));
                    ++i;
                }
            }
            for (const Atom &e : schema.get_effects()) {
                if (e.is_negated()) continue;
                int i = 0;
                for (const Argument &a : e.get_arguments()) {
                    int pos = chase.position(e.get_predicate_symbol_idx(), i++);
                    if (a.is_constant()) continue;
                    if (a.is_fresh_var())
                        chase.fresh_head[placeholder(schema.get_index(), a.get_index()) - BASE]
                            .push_back(pos);
                    else
                        vars[a.get_index()].head.push_back(pos);
                }
            }
            chase.rule_vars.push_back(std::move(vars));
        }
        for (const Axiom &axiom : task.get_axioms()) {
            vector<ChaseAnalysis::Variable> vars(axiom.get_parameters().size());
            for (const Atom &b : axiom.get_body()) {
                if (b.is_negated()) continue;
                int i = 0;
                for (const Argument &a : b.get_arguments()) {
                    if (!a.is_constant() && a.get_index() < int(vars.size()))
                        vars[a.get_index()].body.push_back(
                            chase.position(b.get_predicate_symbol_idx(), i));
                    ++i;
                }
            }
            for (int i = 0; i < axiom.get_head_arity(); ++i)
                vars[i].head.push_back(chase.position(axiom.get_head_predicate(), i));
            chase.rule_vars.push_back(std::move(vars));
        }
        chase.compute(task, schema_of_placeholder, term_argument);
    }

    int num_dependent = 0;
    vector<string> verdict(num_placeholders);
    for (int y = 0; y < num_placeholders; ++y) {
        const ActionSchema &schema = task.get_action_schema_by_index(schema_of_placeholder[y]);
        bool has_argument = false;
        for (char c : term_argument[y]) has_argument = has_argument || c;
        if (!has_argument) {
            // No parameter distinguishes the created objects: the generic
            // constant is the exact (nullary) term. With frontier terms it
            // is a proper term of depth 1 and does not force terms built on
            // it to collapse.
            if (frontier_terms) constants[y].depth = 1;
            verdict[y] = "generic constant (no term arguments)";
            continue;
        }
        if (acyclic_scope && !chase.cyclic[y]) {
            placeholder_terms[y] = 1;
            placeholder_exact[y] = 1;
            verdict[y] = "exact terms";
            continue;
        }
        bool bounded = max_depth > 0;
        if (bounded && scope == "static") {
            vector<bool> in_static(schema.get_parameters().size(), false);
            for (const Atom &p : schema.get_precondition()) {
                if (p.is_negated() ||
                    !task.predicates[p.get_predicate_symbol_idx()].isStaticPredicate())
                    continue;
                for (const Argument &a : p.get_arguments()) {
                    if (!a.is_constant()) in_static[a.get_index()] = true;
                }
            }
            // Terms over all parameters need every parameter bounded by the
            // static information; frontier terms only their arguments.
            for (size_t i = 0; i < in_static.size(); ++i)
                bounded = bounded && (in_static[i] || !term_argument[y][i]);
        }
        if (bounded) {
            placeholder_terms[y] = 1;
            verdict[y] = "terms up to depth " + to_string(max_depth) + " (scope " + scope + ")";
        }
        else {
            verdict[y] = "generic constant";
        }
    }
    for (int y = 0; y < num_placeholders; ++y) {
        if (!placeholder_terms[y]) continue;
        if (!schema_uses_parameters[schema_of_placeholder[y]]) ++num_dependent;
        schema_uses_parameters[schema_of_placeholder[y]] = 1;
        any_uses_parameters = true;
    }
    if (frontier_terms) {
        for (int y = 0; y < num_placeholders; ++y) {
            if (!placeholder_terms[y]) continue;
            bool any_masked = false;
            vector<char> mask(term_argument[y].size());
            for (size_t i = 0; i < mask.size(); ++i) {
                mask[i] = !term_argument[y][i];
                any_masked = any_masked || mask[i];
            }
            if (any_masked) placeholder_mask[y] = std::move(mask);
        }
    }
    else if (any_uses_parameters && Options::param_bool("p2-skolem-mask")) {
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
            for (const FreshVariable &v : schema.get_fresh_variables())
                placeholder_mask[placeholder(schema.get_index(), v.get_index()) - BASE] =
                    irrelevant;
        }
    }
    if (any_uses_parameters || restricted) {
        schema_keeps_action.assign(num_schemas, 0);
        for (const ActionSchema &schema : task.get_action_schemas()) {
            if (schema.get_fresh_variables().empty()) continue;
            if (restricted || schema_uses_parameters[schema.get_index()])
                schema_keeps_action[schema.get_index()] = 1;
        }
    }
    cout << "Object creation in the delete relaxation: " << num_placeholders
         << " generic Skolem constants, Skolem term depth " << max_depth
         << " (scope " << scope << ": " << num_dependent
         << " schemas with parameter-dependent terms)" << endl;
    chase_options = frontier_terms || restricted || report;
    if (frontier_terms || restricted || report) {
        cout << "Chase options: frontier terms " << (frontier_terms ? "on" : "off")
             << ", scope " << (acyclic_scope ? "acyclic" : scope)
             << ", restricted-chase blocking " << (restricted ? "on" : "off") << endl;
    }
    if (report) {
        int num_cyclic = 0;
        for (int y = 0; y < num_placeholders; ++y) {
            const ActionSchema &schema = task.get_action_schema_by_index(schema_of_placeholder[y]);
            string var_name = "?";
            for (const FreshVariable &v : schema.get_fresh_variables())
                if (v.get_index() == constants[y].fresh_var) var_name = v.get_name();
            cout << "Chase analysis: " << schema.get_name() << "#" << schema.get_index()
                 << " " << var_name << ": term arguments (";
            bool first = true;
            for (size_t i = 0; i < term_argument[y].size(); ++i) {
                if (!term_argument[y][i]) continue;
                cout << (first ? "" : " ") << schema.get_parameters()[i].name;
                first = false;
            }
            cout << "), ";
            if (chase.cyclic[y]) {
                cout << "cyclic";
                ++num_cyclic;
            }
            else {
                cout << "acyclic, rank " << chase.rank[y];
            }
            cout << " -> " << verdict[y] << endl;
        }
        cout << "Chase analysis: the delete relaxation is "
             << (num_cyclic == 0 ? "" : "not ")
             << (frontier_terms ? "jointly acyclic (semi-oblivious chase, frontier terms)"
                                : "acyclic for terms over all parameters (oblivious chase)")
             << ": " << num_cyclic << " of " << num_placeholders
             << " fresh variables on or behind a cycle" << endl;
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
