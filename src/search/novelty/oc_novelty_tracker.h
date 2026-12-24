#ifndef SEARCH_NOVELTY_OC_NOVELTY_TRACKER_H_
#define SEARCH_NOVELTY_OC_NOVELTY_TRACKER_H_

#include "object_creation_novelty.h"

#include "../options.h"

#include "../parallel_hashmap/phmap.h"

#include <memory>

/*
 * Glue between a BFWS-style search engine and ObjectCreationNovelty
 * ("--param nov-oc=VARIANT", optionally "--param nov-oc-tiebreak=VARIANT").
 * It owns the primary and the tie-breaking evaluator and the creation
 * sequence of every registered state, so that the R_x, dual-queue and
 * alternated BFWS engines can use the created-object abstractions with a few
 * lines each. The value returned by evaluate() is the open-list key:
 * the primary novelty, refined by the secondary one if there is a tie-breaker
 * (both are in 1..3 for non-goal states, so 4 * primary + secondary).
 */
class OCNoveltyTracker {
    std::unique_ptr<ObjectCreationNovelty> primary;
    std::unique_ptr<ObjectCreationNovelty> tiebreak;
    phmap::flat_hash_map<int, int> sequence_of_state;
    int last_primary = 0;

public:
    static bool is_enabled() { return ObjectCreationNovelty::is_enabled(); }

    OCNoveltyTracker(const Task &task, int width)
        : primary(std::make_unique<ObjectCreationNovelty>(task, width)) {
        if (Options::has_param("nov-oc-tiebreak")) {
            tiebreak = std::make_unique<ObjectCreationNovelty>(
                task, Options::param_int("nov-oc-tiebreak-width", 1),
                Options::param("nov-oc-tiebreak"), primary.get());
        }
    }

    int root_sequence() const { return primary->root_sequence(); }

    int sequence_of(int state_id) const { return sequence_of_state.at(state_id); }

    int child_sequence(int parent_sequence, const ActionSchema &action) {
        return primary->child_sequence(parent_sequence, action);
    }

    // The first sequence registered for a state is kept.
    void set_sequence(int state_id, int sequence) {
        sequence_of_state.insert({state_id, sequence});
    }

    int evaluate(const DBState &state, int sequence, int unsatisfied_goals,
                 int unsatisfied_relevant_atoms,
                 const std::vector<std::pair<int, GroundAtom>> *added_atoms = nullptr) {
        last_primary = primary->compute_novelty(state, sequence, unsatisfied_goals,
                                                unsatisfied_relevant_atoms, added_atoms);
        if (!tiebreak) return last_primary;
        int secondary = tiebreak->compute_novelty(state, sequence, unsatisfied_goals,
                                                  unsatisfied_relevant_atoms, added_atoms);
        return 4 * last_primary + secondary;
    }

    // Primary novelty of the last evaluated state (for pruning decisions).
    int primary_novelty() const { return last_primary; }

    void print_statistics() const { primary->print_statistics(); }
};

#endif  // SEARCH_NOVELTY_OC_NOVELTY_TRACKER_H_
