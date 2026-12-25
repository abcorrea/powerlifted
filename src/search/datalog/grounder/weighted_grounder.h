#ifndef GROUNDER_GROUNDERS_FAST_DOWNWARD_GROUNDER_H_
#define GROUNDER_GROUNDERS_FAST_DOWNWARD_GROUNDER_H_

#include "grounder.h"

#include "../achievers.h"
#include "../datalog_fact.h"
#include "../rule_matcher.h"
#include "../skolem.h"

#include "../../algorithms/priority_queues.h"
#include "../../hash_structures.h"
#include "../../parallel_hashmap/phmap.h"
#include "../../structures.h"

#include <algorithm>
#include <iostream>
#include <limits>
#include <unordered_set>
#include <vector>

namespace datalog {

class RuleBase;

const int HAS_CHEAPER_PATH = -2;

enum {H_ADD, H_MAX};

class WeightedGrounder : public Grounder {
    int is_cheapest_path_to_achieve_fact(Fact &new_fact,
                                         phmap::flat_hash_set<Fact> &reached_facts,
                                         Datalog &lp);

    priority_queues::AdaptiveQueue<int> q;

    // The EDB and state facts are the first facts created each grounding, so they
    // occupy the contiguous fact-index range [0, num_initial_facts). Testing
    // "is this an initial fact" is therefore a single comparison — no need for a
    // per-evaluation hash set of their indices.
    int num_initial_facts;
    std::vector<int> best_achievers;

    // Persistent base: EDB facts whose predicate no rule derives can never
    // collide with a runtime-derived fact, so the first ground() call inserts
    // them into the fact vector once (indices [0, num_base_facts)) and they
    // never enter the reached-facts set; later calls re-push their indices
    // without re-copying or re-hashing them. EDB facts of derivable
    // predicates (kept in improvable_edb) get the classic per-call treatment,
    // because a runtime derivation may improve their cost.
    bool base_initialized;
    int num_base_facts;
    std::vector<Fact> improvable_edb;

    // Member instead of a ground() local so its capacity survives across
    // calls (state facts + derived facts only; see num_base_facts).
    phmap::flat_hash_set<Fact> reached_facts;

    // A* for lightest derivations (Felzenszwalb & McAllester): each call
    // computes exact inside/outside costs of the predicate-level abstraction
    // (one node per predicate, one hyperedge per rule). A predicate with
    // infinite outside cost can never take part in a goal derivation, so its
    // facts skip the queue under either ordering policy. Ordering the queue
    // by f = g + outside truncates the evaluation earlier; outside estimates
    // from an abstraction are admissible and monotone, so the goal still
    // pops at its exact cost, and f = g + outside holds under both
    // aggregations: chain weights add along a derivation even under h^max.
    // Heuristics that extract achievers (h^ff, h^rff) keep the plain cost
    // order instead: the f order pops equally cheap derivations in a
    // different sequence, records different (equally valid) achievers, and
    // thereby changes the extracted relaxed plan, whereas the cost order
    // reproduces the plain Dijkstra grounder's achievers exactly.
    static constexpr int ABSTRACT_INF = std::numeric_limits<int>::max() / 4;
    std::vector<int> abstract_inside;
    std::vector<int> abstract_outside;
    bool order_by_outside;

    void compute_abstract_costs(Datalog &datalog,
                                const std::vector<Fact> &state_facts,
                                int goal_predicate);

    int priority_of(const Fact &fact) const {
        int pred = fact.get_predicate_index();
        // Goal-less evaluation (static-stratum materialization) computes no
        // outside costs and runs as a plain Dijkstra either way.
        int out = pred < int(abstract_outside.size()) ? abstract_outside[pred] : 0;
        if (out >= ABSTRACT_INF) return ABSTRACT_INF;
        return order_by_outside ? fact.get_cost() + out : fact.get_cost();
    }

    // Reused across join() calls so the per-call join key is built in place
    // instead of allocating a fresh vector every time (join() is the hottest
    // path in the grounder). Same small-buffer-optimized type as JoinHashKey.
    utils::small_vector<int, 2> join_key_buffer;

    // Non-empty only with parameter-dependent Skolem terms (skolem.h):
    // skolem_rule[i] is set iff rule i is an effect rule of an object-creating
    // schema whose head mentions the created object.
    std::vector<char> skolem_rule;

    // --param p2-skolem-width=W (0 = unbounded): facts that mention more
    // than W distinct parameter-dependent Skolem terms are not generated.
    // This keeps the relaxation with terms for every creating schema
    // (w1_skolem_scope=all) polynomially bounded: it reasons about each
    // hypothetical object (pair, ...) separately. The bound is incomplete,
    // so callers re-ground with skolem_terms_enabled = false (generic
    // constants only, the plain W1 relaxation) when the goal is unreachable.
    int skolem_width = 0;
public:
    bool skolem_terms_enabled = true;
    bool has_skolem_width() const { return skolem_width > 0 && !skolem_rule.empty(); }
private:

    /*
     * --param chase-restricted=1: restricted-chase blocking of object
     * creation, in cost order (dev/oc-chase-notes.md, D2).
     *
     * A *piece* is the set of add effects of a creating schema that mention
     * one fresh variable v (only pieces with a single fresh variable are
     * handled). When the action atom action-i(theta) is processed with cost
     * c, the piece is *blocked*, i.e., none of its effect rules fires, if
     * some object o (a real object or a Skolem constant) already has every
     * atom of the piece with v := o at stored cost <= c.
     *
     * What is guaranteed:
     * - Stored costs are upper bounds of final costs, and the rules are
     *   positive, so everything derivable from the blocked object is
     *   derivable from the witness o at no greater cost, under max and under
     *   sum. Blocking never makes a derivable constant-only atom (the goal)
     *   underivable, and the blocked program stays a homomorphic image of
     *   the exact relaxation: h^max remains admissible (without
     *   p2-create-penalty) and an infinite value remains a real dead end.
     * - Where created objects are untruncated Skolem terms, the values of
     *   h^add and h^max are *identical* with and without blocking.
     * - The test compares against the cost c of the creating atom at the
     *   moment it is expanded. This is what makes it cost-safe: a restricted
     *   chase in arbitrary order could block a cheap creation with an
     *   expensive witness and overestimate. A witness that only becomes
     *   cheap enough later simply does not block.
     * What is not guaranteed:
     * - With generic constants (or truncated terms) the value may *increase*
     *   (never decrease): one generic constant stands for the objects of all
     *   instantiations, and blocking some of them removes spurious
     *   conflations. The value is still a lower bound of the real
     *   relaxation's value.
     * - Relaxed plans (h^ff), useful atoms and preferred operators may
     *   change: they lose creations that an existing object makes redundant.
     * - Pieces with several fresh variables are never blocked.
     *
     * Atoms of the piece whose predicate occurs in no rule body are ignored
     * by the test (nothing can be derived from them; in typed tasks this is
     * type@object(v), which initial objects do not have).
     */
    struct PieceAtom {
        int predicate;
        // Per argument position: index of the action atom argument (>= 0),
        // -1 for the fresh variable, -2 - c for the constant c.
        std::vector<int> source;
    };
    struct Piece {
        std::vector<PieceAtom> atoms;   // atoms[0] is the anchor
    };
    std::vector<Piece> pieces;
    std::vector<int> piece_of_rule;                      // effect rule -> piece or -1
    std::vector<std::vector<int>> anchors_of_predicate;  // predicate -> pieces anchored on it
    // Per evaluation and piece: instantiation of the bound anchor positions
    // -> indices of the facts that match the anchor (candidate witnesses).
    std::vector<phmap::flat_hash_map<GroundAtom, std::vector<int>, TupleHash>> witnesses;
    std::vector<int> piece_verdict_stamp;
    std::vector<char> piece_verdict;
    int pop_counter = 0;
    bool last_fact_was_new = false;
    bool restricted_check = false;
    unsigned long long cumulative_blocked = 0;
    unsigned long long cumulative_creations = 0;
    unsigned long long check_evaluations = 0;
    unsigned long long check_increased = 0;

    void create_pieces(const Datalog &lp);
    void register_witness(const Fact &fact);
    bool piece_is_blocked(int piece, const Fact &action_fact, const Datalog &datalog);
    int ground_internal(Datalog &datalog, std::vector<Fact> &state_facts, int goal_predicate);
public:
    // Blocking can be switched off per call (used by chase-restricted-check).
    bool restricted_enabled = true;
    unsigned long long get_cumulative_blocked() const { return cumulative_blocked; }
    unsigned long long get_cumulative_creations() const { return cumulative_creations; }
private:

    // Empty with --param p2-constfix=0 (old behaviour): head_duplicates[i] lists,
    // for rule i, the groups of head positions that hold the same variable
    // (e.g. equal(?a, ?a)). The rule application code instantiates only one
    // position per variable; ground() copies it to the others.
    std::vector<std::vector<std::vector<int>>> head_duplicates;

    int queue_pushes;
    int atoms_produced;
    // Sums over all ground() calls of the search. Unlike the per-call
    // counters, nothing resets these, so the planner can report one total at
    // the end of the search.
    unsigned long long cumulative_atoms_produced;
    unsigned long long cumulative_queue_pushes;
    int total_number_of_facts;

protected:
    int heuristic_type;

    RuleMatcher rule_matcher;

    void create_rule_matcher(const Datalog &lp);

    void project(const RuleBase &rule, const Fact &fact, std::vector<Fact>& newfacts);
    void join(RuleBase &rule, const Fact &fact, int position, std::vector<Fact>& newfacts);
    void product(RuleBase &rule, const Fact &fact, int position, std::vector<Fact>& newfacts);

    int aggregation_function(int i, int j) const {
        return (heuristic_type == H_ADD) ? i + j : std::max(i, j);
    }

public:
    WeightedGrounder(const Datalog &lp, int h, bool order_by_outside)
        : order_by_outside(order_by_outside) {
        create_rule_matcher(lp);
        heuristic_type = h;
        queue_pushes = 0;
        atoms_produced = 0;
        cumulative_atoms_produced = 0;
        cumulative_queue_pushes = 0;
        total_number_of_facts = 0;
        base_initialized = false;
        num_base_facts = 0;
    }

    ~WeightedGrounder() override = default;

    int ground(Datalog &datalog, std::vector<Fact> &state_facts, int goal_predicate) override;

    void print_statistics(const Datalog &lp) override {
        std::cout << lp.get_number_of_facts() << " final number of facts" << std::endl;
        std::cout << atoms_produced << " total atoms produced" << std::endl;
        std::cout << queue_pushes << " total queue pushes" << std::endl;
    }

    void print_chase_statistics() const {
        if (Skolem::active() && Skolem::chase_options_set())
            std::cout << "Skolem terms interned: " << Skolem::get_num_terms() << std::endl;
        if (pieces.empty()) return;
        std::cout << "Restricted chase: blocked " << cumulative_blocked << " of "
                  << cumulative_creations << " creating piece instances" << std::endl;
        if (restricted_check)
            std::cout << "chase-restricted-check: " << check_evaluations
                      << " evaluations compared, " << check_increased
                      << " with a higher value under blocking" << std::endl;
    }

    const std::vector<int> &get_best_achiever_indices() const {
        return best_achievers;
    }

    unsigned long long get_cumulative_atoms_produced() const {
        return cumulative_atoms_produced;
    }

    unsigned long long get_cumulative_queue_pushes() const {
        return cumulative_queue_pushes;
    }


};

}

#endif //GROUNDER_GROUNDERS_FAST_DOWNWARD_GROUNDER_H_
