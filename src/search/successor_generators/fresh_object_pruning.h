#ifndef SEARCH_SUCCESSOR_GENERATORS_FRESH_OBJECT_PRUNING_H
#define SEARCH_SUCCESSOR_GENERATORS_FRESH_OBJECT_PRUNING_H

#include "successor_generator.h"

#include "../action.h"
#include "../action_schema.h"
#include "../states/state.h"

#include <memory>
#include <vector>

class Task;

/*
  Redundant-creation pruning ("--param oc_prune_fresh=1").

  A creating action a = A(theta) with fresh variable ?v is pruned in a state
  s when s already contains objects that are indistinguishable from the object
  a would create. The pruning is implemented as a decorator of the successor
  generator, so every search engine can use it.

  Notation: n0 is the number of objects of the task; objects with index >= n0
  are "created". Eff(theta, x) is the set of ground effect atoms of A(theta)
  when ?v is bound to x. atoms(s, x) is the set of atoms of s that mention x.

  The task analysis selects one of two rules (or none) per creating schema.
  Both require a task WITHOUT derived predicates and a schema with exactly
  one fresh variable.

  (M) MONOTONE TASKS. No schema has a delete effect or a negated
      precondition (hence no inequality), and the goal is positive.
      Rule: prune A(theta) in s if there is ANY object x such that all
      positive effects of A(theta), with ?v := x, already hold in s.
      Argument (homomorphism): let o be the object a would create and
      s' = a(s). Let f map o to x and be the identity elsewhere. Then
      f(s') = s, since the effects of a under f already hold in s. In a
      monotone task, if an action b is applicable in a state t, then f(b) is
      applicable in f(t) and f(b(t)) = f(b)(f(t)) (positive preconditions are
      preserved by homomorphisms; there are no deletes; objects created
      later are simply renumbered). The goal is ground over initial objects
      and positive, so it is preserved as well. Hence every plan pi from s'
      yields the plan f(pi) from s, which is one action shorter than a.pi and
      does not cost more. The rule preserves completeness and optimal plan
      cost (non-negative action costs).

  (G) GENERAL TASKS (deletes and negation allowed). Requirements on A:
      (G1) "pure creation": every effect atom of A mentions ?v, A has no
           delete and no nullary effects, and all preconditions of A are
           positive atoms of predicates that no action ever deletes (static
           ones in particular). So a = A(theta), once applicable, stays
           applicable, and it commutes with every action that does not take
           the created object as an argument.
      (G2) no creating schema of the task can take an object created by A
           as an argument.
      Let m be the largest number of parameters of a single schema that can
      be bound to objects created by A (computed from the type atoms and
      static preconditions; m >= 1).
      Rule: prune A(theta) in s if s contains at least m "fresh twins": created
      objects x with atoms(s, x) = Eff(theta, x) exactly, i.e. objects that
      look precisely as if A(theta) had just created them.
      Argument (exchange): let pi be a plan from s whose first action a is
      pruned, o the object it creates, X the set of twins (|X| >= m), and v
      the first action after a that has a member of X + {o} as argument (if
      there is none, o is never used and a can be dropped). By (G2), v is
      not a creating action. v has at most m arguments in X + {o}, which has
      at least m + 1 members, so some z in X + {o} is not an argument of v.
      In a(s), z and o have the same atoms up to their own name, they do not
      occur in static atoms or in the goal (created objects never do), and
      action preconditions only refer to action arguments; so swapping the
      names z and o in the rest of the plan gives a plan again. After the
      swap, no action up to and including v uses o, and by (G1) a can be
      moved behind v (or removed, if o is never used). The transformed plan
      has the same cost or less, and viewed as a sequence of
      creating/non-creating flags it is lexicographically smaller, because a
      moved behind at least one non-creating action. Repeating the step for
      the first pruned creation of a plan therefore terminates with a plan
      that never applies a pruned creation. The rule preserves completeness
      and optimal plan cost. Without (G2), or with a threshold below m, the
      argument fails: an action may need two indistinguishable fresh objects
      at the same time.

  Schemas that satisfy neither (M) nor (G) are never pruned (for example the
  vehicle-building actions of Settlers, which consume resources).

  The pruning is orthogonal to duplicate detection modulo object renaming:
  it removes the creating transition itself instead of merging its result.
*/
class FreshObjectPruning {
    enum class Rule { NONE, MONOTONE, TWINS };

    struct SchemaInfo {
        Rule rule = Rule::NONE;
        int threshold = 1;  // number of twins needed to prune (rule TWINS)
        int pivot = -1;     // effect atom used to enumerate candidates
        std::vector<int> effect_atoms;  // indices of positive, non-nullary effects
    };

    const Task &task;
    int num_initial_objects;
    std::vector<SchemaInfo> info;
    bool any_rule = false;
    long long num_checked = 0;
    long long num_pruned = 0;

    // Scratch data.
    std::vector<int> atoms_per_created_object;
    bool counts_valid = false;

    bool holds(const DBState &state, int predicate, const GroundAtom &atom) const;
    void count_atoms_of_created_objects(const DBState &state);
    GroundAtom ground_effect(const Atom &eff, const LiftedOperatorId &op, int fresh_obj) const;
    int count_compatible_parameters(const ActionSchema &user, const ActionSchema &creator) const;

public:
    explicit FreshObjectPruning(const Task &task);

    bool is_active() const { return any_rule; }

    //! True if the creating operator is redundant in the state.
    bool is_redundant(const DBState &state, const LiftedOperatorId &op);

    //! Remove the redundant creating operators from the list.
    void filter(const DBState &state, std::vector<LiftedOperatorId> &ops);

    void print_statistics() const;
};

/*
  Successor generator decorator that applies FreshObjectPruning to the
  applicable operators computed by the wrapped generator.
*/
class FreshObjectPruningGenerator : public SuccessorGenerator {
    std::unique_ptr<SuccessorGenerator> base;
    FreshObjectPruning pruning;

public:
    FreshObjectPruningGenerator(SuccessorGenerator *base, const Task &task)
        : base(base), pruning(task) {}

    ~FreshObjectPruningGenerator() override { pruning.print_statistics(); }

    std::vector<LiftedOperatorId> get_applicable_actions(const ActionSchema &action,
                                                         const DBState &state) override
    {
        std::vector<LiftedOperatorId> ops = base->get_applicable_actions(action, state);
        if (!action.get_fresh_variables().empty())
            pruning.filter(state, ops);
        return ops;
    }

    std::vector<LiftedOperatorId> get_applicable_actions(const std::vector<ActionSchema> &actions,
                                                         const DBState &state) override
    {
        std::vector<LiftedOperatorId> ops = base->get_applicable_actions(actions, state);
        pruning.filter(state, ops);
        return ops;
    }

    DBState generate_successor(const LiftedOperatorId &op, const ActionSchema &action,
                               const DBState &state) override
    {
        return base->generate_successor(op, action, state);
    }

    const std::vector<std::pair<int, GroundAtom>> &get_added_atoms() const override
    {
        return base->get_added_atoms();
    }
};

#endif  // SEARCH_SUCCESSOR_GENERATORS_FRESH_OBJECT_PRUNING_H
