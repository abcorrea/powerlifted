#ifndef SEARCH_DATALOG_SKOLEM_H_
#define SEARCH_DATALOG_SKOLEM_H_

#include "../structures.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

class ActionSchema;
class DBState;
class LiftedOperatorId;
class Task;

namespace datalog {

/*
 * Skolem constants for the delete relaxation of tasks with object creation.
 *
 * The delete relaxation of an action schema with fresh variables is an
 * existential rule, so the relaxed task is an infinite Datalog program. We
 * bound it with Skolem constants: every fresh variable of every schema gets
 * one *generic* constant, which replaces the fresh variable in the effect
 * rules of the schema. Mapping every object that can ever be created to the
 * generic constant of its creating (schema, fresh variable) is a
 * homomorphism, so everything relaxed-reachable in the real task is
 * reachable in the bounded program (heuristic values are lower bounds of the
 * real relaxation's values, and an infinite value is a real dead end).
 *
 * With depth d > 0 (--param w1_skolem_depth=d, default 1) the constant additionally
 * depends on the instantiation of the creating action (a Skolem *term*
 * f(params)), as long as the nesting depth of the term is at most d; deeper
 * terms collapse to the generic constant. These constants are interned
 * lazily by the grounder. One generic constant conflates all objects a
 * schema can create (a single relaxed truck is bought at every headquarters
 * and is then everywhere at once), which parameter-dependent terms avoid;
 * but they multiply the constants of the program by the number of
 * instantiations of the creating schema. --param w1_skolem_scope selects
 * the schemas that get parameter-dependent terms:
 *   all     every creating schema;
 *   static  (default) only schemas whose instantiations are bounded by the
 *           static information, i.e., every parameter occurs in a positive
 *           precondition over a static predicate.
 *
 * Index range: states contain the task objects [0, n) and objects created
 * during search, which are numbered consecutively from n. Skolem constants
 * live in [BASE, ...), far above anything search can create, so they never
 * collide with real objects and need no remapping when the state grows.
 */
class Skolem {
    struct Constant {
        int schema;
        int fresh_var;                // index of the fresh variable in the schema
        int placeholder;              // generic constant of (schema, fresh_var)
        int depth;                    // nesting depth; generic constants: INF
        std::vector<int> arguments;   // instantiation of the schema parameters
    };

    static bool initialized;
    static int max_depth;
    static std::vector<Constant> constants;
    static int num_placeholders;
    // Indexed by schema: are its created objects parameter-dependent terms?
    static std::vector<char> schema_uses_parameters;
    static bool any_uses_parameters;
    // --param p2-skolem-mask=1: irrelevant_parameter[schema][i] is set iff
    // parameter i of the schema occurs in no effect and in no precondition
    // other than unary static ones. Instantiations that differ only in such
    // parameters create indistinguishable objects, so Skolem terms ignore
    // them (the argument is stored as -1).
    static std::vector<std::vector<char>> irrelevant_parameter;
    // (schema, fresh var index) -> placeholder
    static std::unordered_map<long long, int> placeholder_of;
    static std::unordered_map<GroundAtom, int, TupleHash> interned;

public:
    static constexpr int BASE = 1 << 29;
    static constexpr int INF_DEPTH = 1 << 20;

    // Idempotent. Reserves the generic constants of all fresh variables.
    static void initialize(const Task &task);

    // True iff the task creates objects and a Datalog program was built.
    static bool active() { return initialized && num_placeholders > 0; }

    static int get_max_depth() { return max_depth; }

    static bool is_skolem(int object) { return object >= BASE; }

    // Do the objects created by this schema depend on its parameters?
    static bool uses_parameters(int schema) {
        return any_uses_parameters && schema_uses_parameters[schema];
    }

    static bool any_parameter_dependent() { return any_uses_parameters; }

    static int schema_of(int object) { return constants[object - BASE].schema; }

    static bool is_placeholder(int object) {
        return object >= BASE && object < BASE + num_placeholders;
    }

    static int placeholder(int schema, int fresh_var);

    static int get_num_constants() { return int(constants.size()); }

    // Constant for the fresh variable of 'placeholder' created by the action
    // instantiated with 'args' (object indices of all schema parameters).
    template <class Args>
    static int intern(int placeholder_const, const Args &args);

    static std::string name(int object, const Task &task);

    /*
     * Real object that the Skolem constant 'object' denotes in the successor
     * reached by 'op', or -1 if 'op' does not create it.
     */
    static int resolve(int object, const LiftedOperatorId &op);

    /*
     * Preferred-operator test for creating actions: does the successor
     * 'successor' of 'op' contain a useful atom that mentions objects created
     * by 'op'? Useful atoms of the relaxed plan refer to such objects through
     * Skolem constants, which never occur literally in a state.
     */
    static bool achieves_useful_atom(const Task &task,
                                     const DBState &successor,
                                     const LiftedOperatorId &op,
                                     const std::vector<std::vector<GroundAtom>> &useful_atoms);

    /*
     * Does the state tuple 'tuple' instantiate the useful atom 'pattern'?
     * Positions holding a Skolem constant match any object that did not
     * exist in the initial state (index >= num_initial_objects); all other
     * positions must be equal. For consumers of useful atoms that have no
     * access to the creating operator (e.g. relevant-atom counters).
     */
    static bool matches(const GroundAtom &pattern, const GroundAtom &tuple,
                        int num_initial_objects);
};

template <class Args>
int Skolem::intern(int placeholder_const, const Args &args) {
    int depth = 1;
    const std::vector<char> *mask = nullptr;
    if (!irrelevant_parameter.empty())
        mask = &irrelevant_parameter[constants[placeholder_const - BASE].schema];
    size_t position = 0;
    for (const auto &a : args) {
        int o = a.get_index();
        if (mask && position < mask->size() && (*mask)[position++]) continue;
        if (o >= BASE) {
            depth = std::max(depth, constants[o - BASE].depth + 1);
        }
    }
    if (depth > max_depth) return placeholder_const;
    GroundAtom key;
    key.push_back(placeholder_const);
    position = 0;
    for (const auto &a : args) {
        bool masked = mask && position < mask->size() && (*mask)[position];
        ++position;
        key.push_back(masked ? -1 : a.get_index());
    }
    auto it = interned.find(key);
    if (it != interned.end()) return it->second;
    const Constant &generic = constants[placeholder_const - BASE];
    Constant c{generic.schema, generic.fresh_var, placeholder_const, depth, {}};
    c.arguments.assign(key.begin() + 1, key.end());
    int id = BASE + int(constants.size());
    constants.push_back(std::move(c));
    interned.emplace(std::move(key), id);
    return id;
}

}

#endif
