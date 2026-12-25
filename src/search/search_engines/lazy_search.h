#ifndef SEARCH_LAZY_BEST_FIRST_SEARCH_H
#define SEARCH_LAZY_BEST_FIRST_SEARCH_H


#include "search.h"
#include "search_space.h"
#include "../options.h"
#include "../open_lists/greedy_open_list.h"

template <class PackedStateT>
class LazySearch : public SearchBase {

    int priority_preferred;
    int priority_regular;

    /*
      Fair alternation between the two open lists (default; --param
      p3-alt=0 restores the old behaviour).

      Without it the regular list is only served when the preferred list is
      empty (priority_regular never changes, so the test in get_top_node
      always favours the preferred list). In a finite state space this is
      merely greedy; with object creation the preferred list can be refilled
      forever by ever-new states, and then a state that is only reachable
      through a non-preferred operator is never expanded.

      With fair alternation each list counts how often it was served and the list
      with the smaller count is served next (ties: preferred); progress in
      the heuristic gives the preferred list a credit of 1000 expansions, so
      the search behaves as before while it makes progress and degrades to
      a 1:1 alternation on plateaus.
    */
    const bool fair_alternation;

    void boost_priority_preferred(int inc = 1000) {
        if (fair_alternation)
            priority_preferred -= inc;
        else
            priority_preferred += inc;
    }

protected:
    SearchSpace<PackedStateT> space;

    int heuristic_layer{};
    bool all_operators_preferred;
    bool prune_relaxed_useless_operators;
public:
    explicit LazySearch(bool dual_queue, bool prune) :
        fair_alternation(Options::param_bool("p3-alt", true)),
        all_operators_preferred(dual_queue),
        prune_relaxed_useless_operators(prune)
    {
        priority_preferred = 0;
        priority_regular = 0;
    }

    using StatePackerT = typename PackedStateT::StatePackerT;

    utils::ExitCode search(const Task &task, SuccessorGenerator &generator, Heuristic &heuristic) override;

    void print_statistics() const override;

    StateID get_top_node(GreedyOpenList &preferred, GreedyOpenList &other) {
        if (fair_alternation) {
            bool use_preferred = other.empty() ||
                (!preferred.empty() && priority_preferred <= priority_regular);
            if (use_preferred) {
                ++priority_preferred;
                return preferred.remove_min();
            }
            ++priority_regular;
            return other.remove_min();
        }
        if (priority_preferred >= priority_regular) {
            priority_preferred = std::max(priority_preferred-1, 0);
            if (not preferred.empty()) {
                return preferred.remove_min();
            }
            else {
                return other.remove_min();
            }
        } else {
            if (not other.empty()) {
                return other.remove_min();
            }
            else {
              return preferred.remove_min();
            }
        }
    }
};


#endif  // SEARCH_LAZY_BEST_FIRST_SEARCH_H
