#ifndef SEARCH_SYMMETRY_GARBAGE_H
#define SEARCH_SYMMETRY_GARBAGE_H

#include <cstdint>
#include <vector>

class Task;

/*
  Sound garbage collection of created objects (--param p3-gc=1).

  Created objects can become irrelevant: an action deletes every atom that
  mentions the object except the atoms it received at birth (its type atoms),
  and nothing can ever refer to the object again. Such states differ from
  states without the object only by garbage, but they are different states,
  also modulo renaming, so duplicate detection never merges them and the
  reachable state space contains unboundedly many copies of the same
  situation. The static analysis below decides which objects may be removed
  from a state without changing anything that can happen afterwards.

  Definitions.
  - A predicate is a BIRTH predicate if it is unary, neither static nor
    derived, no action deletes it, and every action that adds it adds it for
    one of its fresh variables. The birth atoms of a created object are hence
    fixed by its creating action and never change. The type predicates of the
    translator are birth predicates, and so is any other unary "tag" that is
    only set at creation. The BIRTH SET B(o) of a created object o is the set
    of birth predicates that hold of o; it is the birth set of the fresh
    variable (of some schema) that created o.
  - A RULE is the precondition of an action schema (a conjunction of literals
    over its parameters; this includes the non-external parameters introduced
    for existential quantifiers and the type atoms of all parameters) or the
    body of an axiom (over the head and the existential variables; universal
    quantifiers and disjunctions are compiled into axioms by the translator).
  - A variable v of a rule is ANCHORED if the rule contains a positive
    literal P(..v..) where P is not '=' and not a birth predicate, i.e., P is
    static, derived, or a fluent that is not a birth predicate. Negative
    literals and (in)equalities never anchor a variable.
  - A birth set B is COLLECTABLE if every variable v of every rule is
    anchored or occurs in a positive literal P(v) of a birth predicate P that
    is not in B. In particular a variable that occurs in no positive literal
    at all (only in negated literals or inequalities, or nowhere) makes every
    birth set uncollectable, and so does a variable whose only positive
    literals are type atoms that the objects of B satisfy.
  - A created object o is DEAD in a state s if every atom of s that mentions
    o is a birth atom; it is GARBAGE if it is dead and B(o) is collectable.

  Claim. Let o be garbage in s and let s' be s without the birth atoms of o.
  Then s and s' are bisimilar (same applicable action instances up to the
  index of o, same costs, same goal status, and corresponding successors
  again differ only by the birth atoms of o). Removing o is thus sound and
  complete and preserves plan costs.

  Argument.
  (1) No satisfying instantiation of a rule in s maps a variable to o. Take a
      variable v. If v is anchored by a positive literal over P: if P is
      static, its atoms only mention original objects (static predicates
      occur in no effect); if P is a non-birth fluent, no such atom mentions
      o because o is dead; if P is derived, see (2). Otherwise v occurs in a
      positive birth literal P(v) with P not in B(o), which is false for o.
      The same holds in s', where o has no atoms at all.
  (2) No derived atom of s mentions o: by induction over the strata and the
      rounds of the fixpoint, the first such atom would be derived by an
      axiom instantiation that maps a head variable to o, and the atoms that
      held before contain no derived atom with o, so (1) excludes it. (Head
      variables are rule variables: one that does not occur positively in
      the body is not anchored, and then no set is collectable.)
  (3) The instantiations that avoid o are the same in s and s'. Positive
      literals: the atoms without o coincide. Negated literals (negation as
      failure, also over derived predicates of lower strata) and
      inequalities: the instantiated atom does not mention o, so it has the
      same truth value in both states; for derived atoms this follows by
      induction over the strata, because by (1) the axiom instantiations are
      the same. Hence the derived atoms, the applicable actions (including
      their hidden parameters) and the goal (ground over original objects)
      agree.
  (4) Effects only mention action parameters, constants and fresh objects,
      so by (1) no successor gains or loses an atom that mentions o: o is
      dead with the same birth set in every successor of s, and applying the
      same action instance to s and s' gives states that again differ only
      by the birth atoms of o (and by the indices of the fresh objects, a
      renaming of created objects, which the canonicalizer handles).

  What the analysis does NOT detect: objects that still have non-birth atoms
  but can never be used (a worker with capacity zero). That needs a
  reachability argument about the atoms, not only about the rules.

  Examples: in a domain where the only parameter of the created type is
  bound by a fluent atom that actions delete (rods and their length), the
  type is collectable. With an untyped parameter, a parameter constrained
  only by its type, or a quantifier ranging over the created type
  ("forall (?c - color) ..." becomes an axiom whose variable has only the
  type atom), it is not.
*/
namespace symmetry {

bool gc_enabled();

class GarbageAnalysis {
public:
    explicit GarbageAnalysis(const Task &task);

    //! Is there any collectable birth set? If not, nothing is ever dropped.
    bool any_collectable() const { return !collectable_masks.empty(); }

    //! Bit of the birth predicate in birth-set masks, or -1.
    int birth_bit(int predicate) const { return bit_of_predicate[predicate]; }

    bool is_collectable(std::uint64_t birth_mask) const;

    void dump(const Task &task) const;

private:
    std::vector<int> bit_of_predicate;
    std::vector<int> birth_predicates;
    //! Birth sets of the fresh variables of all schemas (deduplicated).
    std::vector<std::uint64_t> birth_sets;
    std::vector<std::uint64_t> collectable_masks;
    //! Per rule variable that is not anchored: mask of its positive birth
    //! literals. A set B is collectable iff no such mask is a subset of B.
    std::vector<std::uint64_t> blockers;
};

}  // namespace symmetry

#endif  // SEARCH_SYMMETRY_GARBAGE_H
