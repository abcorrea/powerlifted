#include "fresh_object_pruning.h"

#include "../task.h"

#include <algorithm>
#include <iostream>
#include <set>

using namespace std;

static bool any_true(const vector<bool> &v)
{
    return find(v.begin(), v.end(), true) != v.end();
}

static bool mentions_fresh(const Atom &atom)
{
    for (const Argument &arg : atom.get_arguments())
        if (!arg.is_constant() && arg.is_fresh_var())
            return true;
    return false;
}

static vector<const Atom *> all_preconditions(const ActionSchema &schema)
{
    vector<const Atom *> result;
    for (const Atom &p : schema.get_precondition())
        result.push_back(&p);
    for (const Atom &p : schema.get_static_precondition())
        result.push_back(&p);
    return result;
}

FreshObjectPruning::FreshObjectPruning(const Task &task)
    : task(task), num_initial_objects(task.objects.size())
{
    const auto &schemas = task.get_action_schemas();
    info.resize(schemas.size());

    if (task.has_axioms()) {
        cout << "Fresh-object pruning: disabled (task has derived predicates)." << endl;
        return;
    }

    // Predicates deleted by some action, and whether the task is monotone.
    size_t num_predicates = task.predicates.size();
    vector<bool> deleted(num_predicates, false);
    bool monotone = true;
    for (const ActionSchema &schema : schemas) {
        for (const Atom &eff : schema.get_effects()) {
            if (eff.is_negated()) {
                deleted[eff.get_predicate_symbol_idx()] = true;
                monotone = false;
            }
        }
        const auto &neg_eff = schema.get_negative_nullary_effects();
        for (size_t i = 0; i < neg_eff.size(); ++i) {
            if (neg_eff[i]) {
                deleted[i] = true;
                monotone = false;
            }
        }
        if (any_true(schema.get_negative_nullary_precond()))
            monotone = false;
        for (const Atom *p : all_preconditions(schema))
            if (p->is_negated())
                monotone = false;
    }
    for (const AtomicGoal &g : task.get_goal().goal)
        if (g.is_negated())
            monotone = false;
    if (!task.get_goal().negative_nullary_goals.empty())
        monotone = false;

    for (const ActionSchema &schema : schemas) {
        if (schema.get_fresh_variables().empty())
            continue;
        SchemaInfo &si = info[schema.get_index()];
        string reason;
        if (schema.get_fresh_variables().size() != 1)
            reason = "more than one fresh variable";

        const auto &effects = schema.get_effects();
        bool pure = true;
        for (size_t i = 0; i < effects.size(); ++i) {
            const Atom &eff = effects[i];
            if (eff.is_negated()) {
                pure = false;
                continue;
            }
            if (eff.get_arguments().empty())
                continue;  // nullary effects are handled through the bit vectors
            si.effect_atoms.push_back(i);
            if (!mentions_fresh(eff))
                pure = false;
            else if (si.pivot == -1 ||
                     eff.get_arguments().size() > effects[si.pivot].get_arguments().size())
                si.pivot = i;
        }
        if (any_true(schema.get_positive_nullary_effects()) ||
            any_true(schema.get_negative_nullary_effects()))
            pure = false;
        if (si.pivot == -1 && reason.empty())
            reason = "no effect mentions the created object";

        if (reason.empty() && monotone) {
            // Nullary add effects must already hold for the action to be
            // redundant; to keep the test simple we require that there are none.
            if (any_true(schema.get_positive_nullary_effects()))
                reason = "nullary effects";
            else
                si.rule = Rule::MONOTONE;
        }
        else if (reason.empty()) {
            // (G1) pure creation with undeletable positive preconditions.
            bool stable_precondition = !any_true(schema.get_negative_nullary_precond());
            const auto &pos_nullary = schema.get_positive_nullary_precond();
            for (size_t i = 0; i < pos_nullary.size(); ++i)
                if (pos_nullary[i] && deleted[i])
                    stable_precondition = false;
            for (const Atom *p : all_preconditions(schema))
                if (p->is_negated() || deleted[p->get_predicate_symbol_idx()])
                    stable_precondition = false;
            if (!pure)
                reason = "not a pure creation (has effects on existing objects)";
            else if (!stable_precondition)
                reason = "precondition can be deleted or is negative";
            else {
                // (G2) and the twin threshold m.
                int m = 1;
                bool creators_use_created = false;
                for (const ActionSchema &user : schemas) {
                    int c = count_compatible_parameters(user, schema);
                    m = max(m, c);
                    if (c > 0 && !user.get_fresh_variables().empty())
                        creators_use_created = true;
                }
                if (creators_use_created)
                    reason = "created objects can be arguments of creating actions";
                else {
                    si.rule = Rule::TWINS;
                    si.threshold = m;
                }
            }
        }

        cout << "Fresh-object pruning: schema " << schema.get_name() << ": ";
        if (si.rule == Rule::MONOTONE)
            cout << "rule M (monotone task, subsumption test)";
        else if (si.rule == Rule::TWINS)
            cout << "rule G (exact fresh twins, threshold " << si.threshold << ")";
        else
            cout << "not pruned (" << reason << ")";
        cout << endl;
        if (si.rule != Rule::NONE)
            any_rule = true;
    }
}

/*
  Number of parameters of schema `user` that may be bound to an object
  created by `creator`. A parameter is certainly incompatible if `user` has
  a positive precondition on it that such an object can never satisfy:
    - an atom of a static predicate (created objects do not occur in static
      relations), or
    - a unary atom Q(p) such that Q is only ever added to fresh variables
      (a type predicate, typically) and `creator` does not add Q to its
      created object.
*/
int FreshObjectPruning::count_compatible_parameters(const ActionSchema &user,
                                                    const ActionSchema &creator) const
{
    // Unary predicates the creator gives to its object.
    set<int> creator_unary;
    for (const Atom &eff : creator.get_effects())
        if (!eff.is_negated() && eff.get_arguments().size() == 1 && mentions_fresh(eff))
            creator_unary.insert(eff.get_predicate_symbol_idx());

    auto added_only_to_fresh = [&](int pred) {
        for (const ActionSchema &schema : task.get_action_schemas())
            for (const Atom &eff : schema.get_effects())
                if (!eff.is_negated() && eff.get_predicate_symbol_idx() == pred &&
                    !mentions_fresh(eff))
                    return false;
        return true;
    };

    vector<bool> incompatible(user.get_parameters().size(), false);
    for (const Atom *p : all_preconditions(user)) {
        if (p->is_negated())
            continue;
        int pred = p->get_predicate_symbol_idx();
        bool is_static = task.predicates[pred].isStaticPredicate();
        bool type_like = p->get_arguments().size() == 1 && !is_static &&
                         !creator_unary.count(pred) && added_only_to_fresh(pred);
        // A type-like fluent predicate could still hold for *initial*
        // objects only; created objects of `creator` never get it.
        if (!is_static && !type_like)
            continue;
        for (const Argument &arg : p->get_arguments())
            if (!arg.is_constant() && !arg.is_fresh_var())
                incompatible[arg.get_index()] = true;
    }
    return count(incompatible.begin(), incompatible.end(), false);
}

bool FreshObjectPruning::holds(const DBState &state, int predicate, const GroundAtom &atom) const
{
    if (state.get_tuples_of_relation(predicate).count(atom) > 0)
        return true;
    return task.get_static_info().get_tuples_of_relation(predicate).count(atom) > 0;
}

void FreshObjectPruning::count_atoms_of_created_objects(const DBState &state)
{
    atoms_per_created_object.assign(max(0, state.get_number_objects() - num_initial_objects), 0);
    for (const Relation &relation : state.get_relations()) {
        for (const GroundAtom &tuple : relation.tuples) {
            for (size_t i = 0; i < tuple.size(); ++i) {
                int obj = tuple[i];
                if (obj < num_initial_objects)
                    continue;
                bool seen_before = false;
                for (size_t j = 0; j < i; ++j)
                    if (tuple[j] == obj)
                        seen_before = true;
                if (!seen_before)
                    ++atoms_per_created_object[obj - num_initial_objects];
            }
        }
    }
    counts_valid = true;
}

GroundAtom FreshObjectPruning::ground_effect(const Atom &eff, const LiftedOperatorId &op,
                                             int fresh_obj) const
{
    GroundAtom ga;
    for (const Argument &arg : eff.get_arguments()) {
        if (arg.is_constant())
            ga.push_back(arg.get_index());
        else if (arg.is_fresh_var())
            ga.push_back(fresh_obj);
        else
            ga.push_back(op.get_instantiation()[arg.get_index()]);
    }
    return ga;
}

bool FreshObjectPruning::is_redundant(const DBState &state, const LiftedOperatorId &op)
{
    const SchemaInfo &si = info[op.get_index()];
    if (si.rule == Rule::NONE)
        return false;
    ++num_checked;
    const ActionSchema &schema = task.get_action_schema_by_index(op.get_index());
    const auto &effects = schema.get_effects();
    const Atom &pivot = effects[si.pivot];
    const auto &pivot_args = pivot.get_arguments();

    // Candidates: objects x such that the pivot effect, with the fresh
    // variable bound to x, holds in the state.
    vector<int> candidates;
    for (const GroundAtom &tuple : state.get_tuples_of_relation(pivot.get_predicate_symbol_idx())) {
        int x = -1;
        bool match = true;
        for (size_t i = 0; i < pivot_args.size() && match; ++i) {
            const Argument &arg = pivot_args[i];
            if (arg.is_constant())
                match = tuple[i] == arg.get_index();
            else if (arg.is_fresh_var()) {
                if (x == -1)
                    x = tuple[i];
                else
                    match = x == tuple[i];
            }
            else
                match = tuple[i] == op.get_instantiation()[arg.get_index()];
        }
        if (match && x != -1)
            candidates.push_back(x);
    }
    if (candidates.empty())
        return false;
    sort(candidates.begin(), candidates.end());
    candidates.erase(unique(candidates.begin(), candidates.end()), candidates.end());

    int twins = 0;
    for (int x : candidates) {
        if (si.rule == Rule::TWINS && x < num_initial_objects)
            continue;
        bool all_hold = true;
        set<vector<int>> distinct_atoms;
        for (int e : si.effect_atoms) {
            const Atom &eff = effects[e];
            GroundAtom ga = ground_effect(eff, op, x);
            if (!holds(state, eff.get_predicate_symbol_idx(), ga)) {
                all_hold = false;
                break;
            }
            if (si.rule == Rule::TWINS) {
                vector<int> atom(ga.begin(), ga.end());
                atom.push_back(eff.get_predicate_symbol_idx());
                distinct_atoms.insert(atom);
            }
        }
        if (!all_hold)
            continue;
        if (si.rule == Rule::MONOTONE)
            return true;
        if (!counts_valid)
            count_atoms_of_created_objects(state);
        if (atoms_per_created_object[x - num_initial_objects] == int(distinct_atoms.size())) {
            ++twins;
            if (twins >= si.threshold)
                return true;
        }
    }
    return false;
}

void FreshObjectPruning::filter(const DBState &state, vector<LiftedOperatorId> &ops)
{
    if (!any_rule)
        return;
    counts_valid = false;
    vector<LiftedOperatorId> kept;
    bool removed = false;
    for (size_t i = 0; i < ops.size(); ++i) {
        if (info[ops[i].get_index()].rule != Rule::NONE && is_redundant(state, ops[i])) {
            if (!removed) {
                kept.assign(ops.begin(), ops.begin() + i);
                removed = true;
            }
            ++num_pruned;
        }
        else if (removed) {
            kept.push_back(ops[i]);
        }
    }
    if (removed)
        ops.swap(kept);
}

void FreshObjectPruning::print_statistics() const
{
    cout << "Fresh-object pruning: checked " << num_checked << " creating operator(s), pruned "
         << num_pruned << "." << endl;
}
