#ifndef SEARCH_SEARCH_ENGINES_BEST_FIRST_WIDTH_SEARCH_H_
#define SEARCH_SEARCH_ENGINES_BEST_FIRST_WIDTH_SEARCH_H_

#include "search.h"
#include "search_space.h"

#include "../novelty/atom_counter.h"
#include "../novelty/node_novelty.h"
#include "../novelty/standard_novelty.h"

#include "../options.h"

template <class PackedStateT>
class BestFirstWidthSearch : public SearchBase {
    AtomCounter atom_counter;
    int width;
    int method;
    bool prune_states;
    bool full_novelty_check;
    bool early_stop;

    /*
     * Delete-relaxation heuristic inside BFWS (the "-e" evaluator: add, ff,
     * rff, hmax; works with and without object creation). Nothing below is
     * active unless one of the params is given.
     *
     *   --param p1-key=LIST   comma-separated open-list key, most significant
     *        first, over: w (novelty, refined by nov-oc-tiebreak), gc
     *        (#unsatisfied goals), h (heuristic value), p (0 for successors
     *        reached by a preferred operator, else 1), r (#unachieved
     *        relevant atoms, R_x variants), g. Default "w,gc,g".
     *   --param p1-part=gc|h|gc+h   novelty partition: (#g, #r) [default],
     *        (h, #r), or (#g, #r and h). The last two need nov-oc=...
     *   --param p1-h-eval=lazy|eager   lazy (default): a state is evaluated
     *        when it is expanded and its successors inherit the value (one
     *        evaluation per expansion); eager: every new successor is
     *        evaluated (and the parent once more for preferred operators).
     *   --param p1-h-max-w=K   sparse lazy evaluation: only states whose
     *        (primary) novelty is at most K are evaluated when expanded; the
     *        others pass the inherited value on and have no preferred
     *        successors. Default 3 (evaluate every expanded state).
     *   --param p1-dq=1   second open list with the preferred successors,
     *        served first while it has priority (boosted by 1000 whenever
     *        the best h improves), as in lazy-po / dq-bfws.
     * Preferred operators: the successor contains a useful atom of the
     * relaxed plan of its parent, including atoms over objects that the
     * operator creates (Skolem::achieves_useful_atom). States with infinite
     * h are pruned (safe: the relaxation over-approximates reachability).
     */
    enum KeyToken { KEY_W, KEY_GC, KEY_H, KEY_P, KEY_R, KEY_G };
    std::vector<int> key_tokens;
    bool use_h = false;
    bool use_preferred = false;
    bool eager_h = false;
    bool dual_queue = false;
    int h_max_novelty = 3;
    bool partition_h_first = false;
    bool partition_h_second = false;

protected:
    SearchSpace<PackedStateT> space;

    int heuristic_layer{};

    AtomCounter initialize_counter_with_gc(const Task &task);

public:

    explicit BestFirstWidthSearch(int width, const Options &opt, int method);

    using StatePackerT = typename PackedStateT::StatePackerT;

    utils::ExitCode search(const Task &task, SuccessorGenerator &generator, Heuristic &heuristic) override;

    void print_statistics() const override;
    AtomCounter initialize_counter_with_useful_atoms(const Task &task);
};

#endif //SEARCH_SEARCH_ENGINES_BEST_FIRST_WIDTH_SEARCH_H_
