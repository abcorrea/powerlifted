#ifndef SEARCH_SYMMETRY_CANONICALIZER_H
#define SEARCH_SYMMETRY_CANONICALIZER_H

#include "../structures.h"

#include <cstdint>
#include <memory>
#include <vector>

class DBState;
class LiftedOperatorId;
class SuccessorGenerator;
class Task;

namespace symmetry {
class GarbageAnalysis;
}

/*
  Symmetry reduction over created objects.

  Objects created by ":new" effects have no identity: two states that differ
  only by a renaming of the created objects are equivalent. The canonicalizer
  computes, for a state, a renaming of its created objects that depends (as
  far as possible) only on the structure of the state and not on the incoming
  object indices. The state packer applies it before duplicate detection, so
  every search engine stores and expands canonical states only.

  Any renaming of created objects is sound, so the quality of the
  canonical form only affects how many symmetric duplicates are detected.

  Experimental parameters (--param KEY=VALUE):
    sym-canonical=1   enable canonicalization in the state packer
    sym-refine=0      no colour refinement: only compact the object indices
                      (drop dead objects), keeping the incoming order
    sym-ir=0          leave ties of the colour refinement in incoming order
                      instead of breaking them by individualization-refinement
    sym-trace=1       prune the individualization candidates with a
                      refinement invariant (exact, costs extra refinements)
    sym-leaves=N      explore up to N leaves of the individualization tree
                      and keep the smallest canonical form (default 1: greedy)
    sym-validate=0/1  replay every plan from the initial state with the plain
                      successor generator and check applicability and the
                      goal (default: on iff sym-canonical is on)
    p3-gc=1           also drop garbage objects: created objects that only
                      have their birth (type) atoms left and provably can
                      never matter again (see symmetry/garbage.h). Implies
                      sym-canonical=1.
*/
namespace symmetry {

bool canonical_enabled();
bool validation_enabled();

class Canonicalizer {
public:
    explicit Canonicalizer(int num_original_objects);

    //! With garbage collection if --param p3-gc=1 (see garbage.h).
    explicit Canonicalizer(const Task &task);

    /*
      Compute the canonical renaming of the created objects of the state.
      Returns false if the renaming is the identity (the state is already
      canonical), in which case get_renaming() must not be used.
    */
    bool compute(const DBState &state);

    //! Maps (object index - number of original objects) to the new object
    //! index, or to -1 for objects that occur in no atom of the state and
    //! for garbage objects (whose atoms must be dropped).
    const std::vector<int> &get_renaming() const { return renaming; }

    int get_new_number_objects() const { return num_original + num_live; }

    int rename(int obj) const { return obj < num_original ? obj : renaming[obj - num_original]; }

    //! Build the renamed state (after a compute() call that returned true).
    DBState apply(const DBState &state) const;

private:
    struct DynAtom {
        int predicate;
        const GroundAtom *args;
    };

    int count_classes(const std::vector<std::uint64_t> &col);
    int refine(std::vector<std::uint64_t> &col, int classes);
    void search_ir(const std::vector<std::uint64_t> &col, int classes);
    void leaf(const std::vector<std::uint64_t> &col);
    void order_by_colour(const std::vector<std::uint64_t> &col, std::vector<int> &order) const;

    const int num_original;
    const bool use_refinement;
    const bool use_ir;
    const bool use_trace;
    const int max_leaves;
    std::shared_ptr<const GarbageAnalysis> garbage;
    std::vector<std::uint64_t> birth_mask;

    // Per-call scratch data.
    int num_live;
    std::vector<DynAtom> atoms;
    std::vector<int> live;  // created-object offsets that occur in some atom
    std::vector<std::uint64_t> colour, acc, scratch;
    std::vector<int> renaming;
    int leaves;
    bool leaves_differ;
    std::vector<int> best_order;
    std::vector<std::vector<int>> best_form;
};

/*
  Plans found on canonical states refer, in each step, to the object indices
  of the canonical parent state. Translate such a plan into a plan for the
  plain semantics (a created object gets the next free index) by replaying it
  from the initial state while tracking the renamings.
*/
std::vector<LiftedOperatorId> decanonicalize_plan(const std::vector<LiftedOperatorId> &plan,
                                                  const Task &task,
                                                  SuccessorGenerator &generator);

/*
  Replay the plan from the initial state with the plain successor generator:
  every step must be among the applicable actions of the current state (with
  the same instantiation and created objects) and the final state must
  satisfy the goal.
*/
bool validate_plan(const std::vector<LiftedOperatorId> &plan,
                   const Task &task,
                   SuccessorGenerator &generator);

void print_statistics();

}  // namespace symmetry

#endif  // SEARCH_SYMMETRY_CANONICALIZER_H
