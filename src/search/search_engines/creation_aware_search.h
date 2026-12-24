#ifndef SEARCH_CREATION_AWARE_SEARCH_H
#define SEARCH_CREATION_AWARE_SEARCH_H

#include "search.h"
#include "search_space.h"

#include <array>
#include <deque>
#include <map>
#include <string>
#include <unordered_set>
#include <vector>

/*
  Greedy best-first search engines that treat object creation as a
  first-class decision.

  The number of created objects of a state, c(s), is the number of objects
  of s minus the number of objects of the task. Every creating action
  increases c by the number of its fresh variables and c never decreases, so
  c partitions the state space into layers. Each created object adds ground
  actions to every later state, which plain GBFS does not control. This
  engine offers several orthogonal mechanisms on top of eager GBFS (they can
  be combined; with all of them switched off, "oc-gbfs" expands exactly the
  same states as "gbfs"):

  oc_key=hg|hcg|hw|chg     ordering of the open list:
                             hg  : (h, g)                  [GBFS, default]
                             hcg : (h, c, g)               [tie-break on c]
                             hw  : (h + oc_w * c, g)       [penalise objects]
                             chg : (c, h, g)               [fewest objects first]
  oc_strata=none|alt|bias  one open list per value of c. "alt" serves the
                           non-empty lists round-robin, "bias" serves list c
                           oc_strata_base (default 2) times less often than
                           list c-1.
  oc_bound=K               creation-bounded iterated search: states with
                           c > bound are parked (not expanded). The bound
                           starts at K and is raised by oc_bound_step
                           (default 1) when the open list runs empty, or
                           after oc_bound_budget expansions in the current
                           iteration (0 = only when empty; the budget is
                           multiplied by oc_bound_budget_mult, default 2,
                           after every raise). The frontier is reused: parked
                           states are released, nothing is searched twice.
  oc_defer=off|local|stall|empty
                           creation as a last resort (partial expansion).
                           Expanding a state generates only its non-creating
                           successors; its creating successors are kept as
                           one deferred entry:
                             local : the entry is queued in the open list
                                     with the key of the state itself plus
                                     oc_defer_slack on h, behind all regular
                                     entries of that h. It is served when no
                                     open state is better than the state
                                     was, i.e. when the non-creating
                                     descendants made no progress.
                             stall : separate queue ordered by (h, c, g),
                                     served when the open list is empty or
                                     after oc_defer_stall expansions without
                                     a new best h (the patience is halved
                                     after each deferred expansion without
                                     progress and reset on progress).
                             empty : separate queue, served only when the
                                     open list is empty.
  oc_anytime=1             keep searching after a plan was found and prune
                           with its cost (g >= best cost), printing and
                           saving every improved plan.
  oc_validate=0            disable the replay check of plans (every plan is
                           re-executed from the initial state before it is
                           reported; enabled by default).

  Search names are presets of these parameters (explicit --param values
  override the preset):
    oc-gbfs          no preset
    ocb-gbfs         oc_bound=0
    ocb-gbfs-budget  oc_bound=0 oc_bound_budget=1000
    oct-gbfs         oc_key=hcg
    ocw-gbfs         oc_key=hw
    ocs-gbfs         oc_strata=alt
    ocs-gbfs-bias    oc_strata=bias
    ocd-gbfs         oc_defer=local
    ocd-gbfs-stall   oc_defer=stall
    ocd-gbfs-empty   oc_defer=empty

  All engines use the heuristic only through Heuristic::compute_heuristic.
  Redundant-creation pruning (--param oc_prune_fresh=1) is implemented in
  the successor generator (see fresh_object_pruning.h) and therefore works
  with every engine.
*/
template <class PackedStateT>
class CreationAwareSearch : public SearchBase {
public:
    using StatePackerT = typename PackedStateT::StatePackerT;

    explicit CreationAwareSearch(const std::string &preset);

    utils::ExitCode search(const Task &task, SuccessorGenerator &generator,
                           Heuristic &heuristic) override;

    void print_statistics() const override;

private:
    enum class KeyType { HG, HCG, HW, CHG };
    enum class Strata { NONE, ALT, BIAS };
    enum class Defer { OFF, LOCAL, STALL, EMPTY };

    using Key = std::array<int, 4>;
    struct Entry {
        StateID id;
        bool creation;  // deferred expansion of the creating successors
    };

    //! A set of bucket queues, one per stratum.
    class Open {
        using Queue = std::map<Key, std::deque<Entry>>;
        std::vector<Queue> strata;
        std::vector<double> priority;
        std::vector<long long> sizes;
        long long total = 0;
        int last = -1;
        int round_limit = 0;
        Strata mode = Strata::NONE;
        double base = 2.0;

    public:
        void configure(Strata mode_, double base_)
        {
            mode = mode_;
            base = base_;
        }
        bool empty() const { return total == 0; }
        long long size() const { return total; }
        void push(int stratum, const Key &key, Entry entry);
        Entry pop();
    };

    // Configuration.
    KeyType key_type = KeyType::HG;
    int weight = 1;
    Strata strata = Strata::NONE;
    double strata_base = 2.0;
    bool bounded = false;
    int bound = 0;
    int bound_step = 1;
    long long bound_budget = 0;
    double bound_budget_mult = 2.0;
    Defer defer = Defer::OFF;
    int defer_slack = 0;
    long long defer_stall = 1000;
    bool anytime = false;
    bool validate = true;

    // Search data.
    SearchSpace<PackedStateT> space;
    Open open;
    Open deferred;                                 // used by STALL and EMPTY
    std::map<int, std::vector<StateID>> parked;    // c -> states beyond the bound
    std::unordered_set<int> creation_expanded;     // states whose creations were generated
    std::unordered_set<int> creation_pending;      // states with a queued deferred entry
    int num_initial_objects = 0;
    int heuristic_layer = 0;
    int best_cost = -1;
    long long stage_expansions = 0;
    long long since_progress = 0;
    long long patience = 0;
    long long num_deferred_expansions = 0;
    long long num_parked = 0;
    long long num_bound_raises = 0;
    long long num_cost_pruned = 0;
    int max_created_expanded = 0;
    int num_solutions = 0;

    Key make_key(int h, int g, int c) const;
    void enqueue(StateID id, int h, int g, int c);
    bool raise_bound();
    void apply_operator(const Task &task, SuccessorGenerator &generator, Heuristic &heuristic,
                        StatePackerT &packer, StateID parent_id, const DBState &state,
                        const LiftedOperatorId &op_id);
    bool validate_plan(const Task &task, SuccessorGenerator &generator,
                       const std::vector<LiftedOperatorId> &plan, int expected_cost) const;
};

#endif  // SEARCH_CREATION_AWARE_SEARCH_H
