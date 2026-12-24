#include "creation_aware_search.h"

#include "utils.h"

#include "../action.h"
#include "../options.h"
#include "../task.h"

#include "../heuristics/heuristic.h"
#include "../states/sparse_states.h"
#include "../successor_generators/successor_generator.h"
#include "../symmetry/canonicalizer.h"
#include "../utils/string_utils.h"
#include "../utils/timer.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>

using namespace std;

/* ------------------------------ open list ------------------------------ */

template <class PackedStateT>
void CreationAwareSearch<PackedStateT>::Open::push(int stratum, const Key &key, Entry entry)
{
    if (mode == Strata::NONE)
        stratum = 0;
    if (stratum >= int(strata.size())) {
        // A new stratum starts with the largest priority value in use, so
        // that it does not get a burst of expansions to "catch up".
        double start = 0;
        for (double p : priority)
            start = max(start, p);
        strata.resize(stratum + 1);
        priority.resize(stratum + 1, start);
        sizes.resize(stratum + 1, 0);
    }
    strata[stratum][key].push_back(entry);
    ++sizes[stratum];
    ++total;
}

template <class PackedStateT>
typename CreationAwareSearch<PackedStateT>::Entry CreationAwareSearch<PackedStateT>::Open::pop()
{
    assert(total > 0);
    int n = strata.size();
    int chosen = -1;
    if (mode == Strata::ALT) {
        // Round-robin. Strata that appear during a round are served from
        // the next round on; otherwise every expansion of the newest
        // stratum would create the stratum that is served next, and the
        // round would never wrap around.
        for (int s = last + 1; s < round_limit; ++s) {
            if (sizes[s] > 0) {
                chosen = s;
                break;
            }
        }
        if (chosen == -1) {
            round_limit = n;
            for (int s = 0; s < n; ++s) {
                if (sizes[s] > 0) {
                    chosen = s;
                    break;
                }
            }
        }
    }
    else if (mode == Strata::BIAS) {
        for (int s = 0; s < n; ++s)
            if (sizes[s] > 0 && (chosen == -1 || priority[s] < priority[chosen]))
                chosen = s;
        priority[chosen] += pow(base, min(chosen, 60));
    }
    else {
        chosen = 0;
    }
    last = chosen;
    Queue &queue = strata[chosen];
    auto it = queue.begin();
    Entry result = it->second.front();
    it->second.pop_front();
    if (it->second.empty())
        queue.erase(it);
    --sizes[chosen];
    --total;
    return result;
}

/* ---------------------------- configuration ---------------------------- */

template <class PackedStateT>
CreationAwareSearch<PackedStateT>::CreationAwareSearch(const std::string &preset)
{
    string key = "hg", strata_name = "none", defer_name = "off";
    int preset_bound = -1;
    long long preset_budget = 0;
    if (utils::iequals(preset, "ocb-gbfs")) {
        preset_bound = 0;
    }
    else if (utils::iequals(preset, "ocb-gbfs-budget")) {
        preset_bound = 0;
        preset_budget = 1000;
    }
    else if (utils::iequals(preset, "oct-gbfs")) {
        key = "hcg";
    }
    else if (utils::iequals(preset, "ocw-gbfs")) {
        key = "hw";
    }
    else if (utils::iequals(preset, "ocs-gbfs")) {
        strata_name = "alt";
    }
    else if (utils::iequals(preset, "ocs-gbfs-bias")) {
        strata_name = "bias";
    }
    else if (utils::iequals(preset, "ocd-gbfs")) {
        defer_name = "local";
    }
    else if (utils::iequals(preset, "ocd-gbfs-stall")) {
        defer_name = "stall";
    }
    else if (utils::iequals(preset, "ocd-gbfs-empty")) {
        defer_name = "empty";
    }

    key = Options::param("oc_key", key);
    if (key == "hg") key_type = KeyType::HG;
    else if (key == "hcg") key_type = KeyType::HCG;
    else if (key == "hw") key_type = KeyType::HW;
    else if (key == "chg") key_type = KeyType::CHG;
    else {
        cerr << "Invalid value for oc_key: " << key << endl;
        utils::exit_with(utils::ExitCode::SEARCH_INPUT_ERROR);
    }
    weight = Options::param_int("oc_w", 1);

    strata_name = Options::param("oc_strata", strata_name);
    if (strata_name == "none") strata = Strata::NONE;
    else if (strata_name == "alt") strata = Strata::ALT;
    else if (strata_name == "bias") strata = Strata::BIAS;
    else {
        cerr << "Invalid value for oc_strata: " << strata_name << endl;
        utils::exit_with(utils::ExitCode::SEARCH_INPUT_ERROR);
    }
    strata_base = stod(Options::param("oc_strata_base", "2"));

    int b = Options::param_int("oc_bound", preset_bound);
    bounded = b >= 0;
    bound = max(0, b);
    bound_step = max(1, Options::param_int("oc_bound_step", 1));
    bound_budget = stoll(Options::param("oc_bound_budget", to_string(preset_budget)));
    bound_budget_mult = stod(Options::param("oc_bound_budget_mult", "2"));

    defer_name = Options::param("oc_defer", defer_name);
    if (defer_name == "off") defer = Defer::OFF;
    else if (defer_name == "local") defer = Defer::LOCAL;
    else if (defer_name == "stall") defer = Defer::STALL;
    else if (defer_name == "empty") defer = Defer::EMPTY;
    else {
        cerr << "Invalid value for oc_defer: " << defer_name << endl;
        utils::exit_with(utils::ExitCode::SEARCH_INPUT_ERROR);
    }
    defer_slack = Options::param_int("oc_defer_slack", 0);
    defer_stall = max(1ll, stoll(Options::param("oc_defer_stall", "1000")));

    anytime = Options::param_bool("oc_anytime", false);
    validate = Options::param_bool("oc_validate", true);

    open.configure(strata, strata_base);
    deferred.configure(Strata::NONE, 2.0);

    cout << "Creation-aware search: key=" << key;
    if (key_type == KeyType::HW)
        cout << " (w=" << weight << ")";
    cout << " strata=" << strata_name;
    if (bounded)
        cout << " bound=" << bound << "+" << bound_step << " budget=" << bound_budget << "x"
             << bound_budget_mult;
    else
        cout << " bound=off";
    cout << " defer=" << defer_name;
    if (defer == Defer::LOCAL)
        cout << " (slack=" << defer_slack << ")";
    if (defer == Defer::STALL)
        cout << " (stall=" << defer_stall << ")";
    cout << " anytime=" << anytime << " validate=" << validate << endl;
}

/* -------------------------------- search -------------------------------- */

template <class PackedStateT>
typename CreationAwareSearch<PackedStateT>::Key
CreationAwareSearch<PackedStateT>::make_key(int h, int g, int c) const
{
    switch (key_type) {
    case KeyType::HCG:
        return {h, 0, c, g};
    case KeyType::HW:
        return {h + weight * c, 0, 0, g};
    case KeyType::CHG:
        return {c, 0, h, g};
    default:
        return {h, 0, 0, g};
    }
}

template <class PackedStateT>
void CreationAwareSearch<PackedStateT>::enqueue(StateID id, int h, int g, int c)
{
    if (bounded && c > bound) {
        parked[c].push_back(id);
        ++num_parked;
        return;
    }
    open.push(c, make_key(h, g, c), Entry{id, false});
}

template <class PackedStateT>
bool CreationAwareSearch<PackedStateT>::raise_bound()
{
    if (!bounded || parked.empty())
        return false;
    // Raise by the step, but at least to the smallest parked layer.
    bound = max(bound + bound_step, parked.begin()->first);
    long long released = 0;
    while (!parked.empty() && parked.begin()->first <= bound) {
        int c = parked.begin()->first;
        for (StateID id : parked.begin()->second) {
            const SearchNode &node = space.get_node(id);
            if (node.status == SearchNode::Status::OPEN) {
                open.push(c, make_key(node.h, node.g, c), Entry{id, false});
                ++released;
            }
        }
        parked.erase(parked.begin());
    }
    ++num_bound_raises;
    cout << "Creation bound raised to " << bound << " [released " << released
         << " state(s), expansions: " << statistics.get_expanded() << "]" << endl;
    stage_expansions = 0;
    return true;
}

template <class PackedStateT>
void CreationAwareSearch<PackedStateT>::apply_operator(
    const Task &task, SuccessorGenerator &generator, Heuristic &heuristic, StatePackerT &packer,
    StateID parent_id, const DBState &state, const LiftedOperatorId &op_id)
{
    const ActionSchema &action = task.get_action_schema_by_index(op_id.get_index());
    int dist = space.get_node(parent_id).g + action.get_cost();
    if (best_cost >= 0 && dist >= best_cost) {
        ++num_cost_pruned;
        return;
    }
    DBState s = generator.generate_successor(op_id, action, state);
    int c = s.get_number_objects() - num_initial_objects;
    SearchNode &child = space.insert_or_get_previous_node(packer.pack(s), op_id, parent_id);
    if (child.status == SearchNode::Status::NEW) {
        int h = heuristic.compute_heuristic(s, task);
        statistics.inc_evaluations();
        // The node may have been registered earlier through a path that
        // was pruned by the cost bound; make sure it points to this path.
        child.op = op_id;
        child.parent_state_id = parent_id;
        child.open(dist, h);
        if (h == UNSOLVABLE_STATE) {
            statistics.inc_dead_ends();
            statistics.inc_pruned_states();
            return;
        }
        statistics.inc_evaluated_states();
        enqueue(child.state_id, h, dist, c);
    }
    else if (dist < child.g && child.h != UNSOLVABLE_STATE) {
        // Cheaper path: reopen with the memoized h value. Unlike "gbfs" we
        // also redirect the parent pointer, so that g is an upper bound on
        // the cost of the path that plan extraction follows (needed for
        // cost-bound pruning). g values only decrease, so no cycle can form.
        child.op = op_id;
        child.parent_state_id = parent_id;
        child.open(dist, child.h);
        statistics.inc_reopened();
        enqueue(child.state_id, child.h, dist, c);
    }
}

/*
  Re-execute the plan from the initial state with the successor generator:
  every operator must be among the applicable operators of its state (same
  schema, arguments and created objects), the final state must satisfy the
  goal and the cost must match. This guards against errors in duplicate
  detection, parking and deferred expansion.
*/
template <class PackedStateT>
bool CreationAwareSearch<PackedStateT>::validate_plan(const Task &task,
                                                      SuccessorGenerator &generator,
                                                      const vector<LiftedOperatorId> &plan,
                                                      int expected_cost) const
{
    DBState state = task.initial_state;
    int cost = 0;
    for (size_t step = 0; step < plan.size(); ++step) {
        const LiftedOperatorId &op = plan[step];
        const ActionSchema &action = task.get_action_schema_by_index(op.get_index());
        bool applicable = false;
        for (const LiftedOperatorId &other : generator.get_applicable_actions(action, state)) {
            if (other.get_instantiation() == op.get_instantiation() &&
                other.get_fresh_vars_mapping() == op.get_fresh_vars_mapping()) {
                applicable = true;
                break;
            }
        }
        if (!applicable) {
            cerr << "Plan validation failed: step " << step + 1 << " (" << action.get_name()
                 << ") is not applicable." << endl;
            return false;
        }
        state = generator.generate_successor(op, action, state);
        cost += action.get_cost();
    }
    if (!task.is_goal(state)) {
        cerr << "Plan validation failed: the final state is not a goal state." << endl;
        return false;
    }
    if (cost != expected_cost) {
        cerr << "Plan validation failed: cost mismatch." << endl;
        return false;
    }
    return true;
}

template <class PackedStateT>
utils::ExitCode CreationAwareSearch<PackedStateT>::search(const Task &task,
                                                          SuccessorGenerator &generator,
                                                          Heuristic &heuristic)
{
    cout << "Starting creation-aware greedy best first search" << endl;
    clock_t timer_start = clock();
    const auto &action_schemas = task.get_action_schemas();
    StatePackerT packer(task);
    num_initial_objects = task.objects.size();

    vector<bool> is_creating(action_schemas.size(), false);
    for (const ActionSchema &schema : action_schemas)
        is_creating[schema.get_index()] = !schema.get_fresh_variables().empty();

    SearchNode &root_node = space.insert_or_get_previous_node(
        packer.pack(task.initial_state), LiftedOperatorId::no_operator, StateID::no_state);
    utils::Timer t;
    heuristic_layer = heuristic.compute_heuristic(task.initial_state, task);
    t.stop();
    cout << "Time to evaluate initial state: " << t() << endl;
    root_node.open(0, heuristic_layer);
    if (heuristic_layer == numeric_limits<int>::max()) {
        cerr << "Initial state is unsolvable!" << endl;
        exit(1);
    }
    statistics.inc_evaluations();
    cout << "Initial heuristic value " << heuristic_layer << endl;
    statistics.report_f_value_progress(heuristic_layer);
    enqueue(root_node.state_id, heuristic_layer, 0,
            task.initial_state.get_number_objects() - num_initial_objects);

    patience = defer_stall;
    double budget = bound_budget;

    while (true) {
        bool take_deferred = false;
        if (open.empty()) {
            if (!deferred.empty()) {
                take_deferred = true;
            }
            else if (raise_bound()) {
                budget *= bound_budget_mult;
                continue;
            }
            else {
                break;
            }
        }
        else {
            if (bounded && bound_budget > 0 && stage_expansions >= budget && raise_bound())
                budget *= bound_budget_mult;
            if (defer == Defer::STALL && !deferred.empty() && since_progress >= patience)
                take_deferred = true;
        }

        Entry entry = take_deferred ? deferred.pop() : open.pop();
        if (take_deferred) {
            since_progress = 0;
            patience = max(1ll, patience / 2);
        }
        StateID sid = entry.id;
        SearchNode &node = space.get_node(sid);

        if (entry.creation) {
            // Deferred expansion: generate the creating successors only.
            creation_pending.erase(sid.id());
            if (best_cost >= 0 && node.g >= best_cost)
                continue;
            creation_expanded.insert(sid.id());
            ++num_deferred_expansions;
            ++stage_expansions;
            statistics.inc_expanded();
            DBState state = packer.unpack(space.get_state(sid));
            for (const ActionSchema &schema : action_schemas) {
                if (!is_creating[schema.get_index()])
                    continue;
                const auto applicable = generator.get_applicable_actions(schema, state);
                statistics.inc_generated(applicable.size());
                for (const LiftedOperatorId &op_id : applicable)
                    apply_operator(task, generator, heuristic, packer, sid, state, op_id);
            }
            continue;
        }

        if (node.status == SearchNode::Status::CLOSED)
            continue;
        int h = node.h;
        node.close();
        if (best_cost >= 0 && node.g >= best_cost) {
            ++num_cost_pruned;
            continue;
        }
        statistics.report_f_value_progress(h);
        statistics.inc_expanded();
        ++stage_expansions;
        ++since_progress;

        if (h < heuristic_layer) {
            heuristic_layer = h;
            since_progress = 0;
            patience = defer_stall;
            cout << "New heuristic value expanded: h=" << h
                 << " [expansions: " << statistics.get_expanded()
                 << ", evaluations: " << statistics.get_evaluations()
                 << ", generations: " << statistics.get_generated()
                 << ", time: " << double(clock() - timer_start) / CLOCKS_PER_SEC << "]" << '\n';
        }

        DBState state = packer.unpack(space.get_state(sid));
        int created = state.get_number_objects() - num_initial_objects;
        max_created_expanded = max(max_created_expanded, created);

        if (task.is_goal(state)) {
            auto plan = space.extract_plan(node);
            // With duplicate detection modulo renaming of created objects
            // (--param sym-canonical=1) the stored operators refer to
            // canonical object names and must be translated back.
            if (symmetry::canonical_enabled() && task.has_object_creation())
                plan = symmetry::decanonicalize_plan(plan, task, generator);
            int cost = 0;
            for (const LiftedOperatorId &op : plan)
                cost += task.get_action_schema_by_index(op.get_index()).get_cost();
            if (validate && !validate_plan(task, generator, plan, cost)) {
                cerr << "ERROR: the search produced an invalid plan." << endl;
                utils::exit_with(utils::ExitCode::SEARCH_CRITICAL_ERROR);
            }
            if (best_cost >= 0 && cost >= best_cost)
                continue;
            best_cost = cost;
            ++num_solutions;
            print_goal_found(generator, timer_start);
            print_plan(plan, task);
            cout << "Objects created by the plan: " << created << endl;
            if (!anytime)
                return utils::ExitCode::SUCCESS;
            // Anytime mode: the process may be killed at any time, so make
            // the intermediate result visible in the standard format.
            cout << "Expanded " << statistics.get_expanded() << " state(s)." << endl;
            cout << "Solution found." << endl;
            continue;
        }

        const auto applicable = generator.get_applicable_actions(action_schemas, state);
        statistics.inc_generated(applicable.size());

        // Creating successors are deferred unless they were already
        // generated for this state (then the state was reopened and its
        // creating successors must see the new g value as well).
        bool defer_here = defer != Defer::OFF && !creation_expanded.count(sid.id());
        bool has_deferred = false;
        for (const LiftedOperatorId &op_id : applicable) {
            if (defer_here && is_creating[op_id.get_index()]) {
                has_deferred = true;
                continue;
            }
            apply_operator(task, generator, heuristic, packer, sid, state, op_id);
        }
        if (has_deferred && creation_pending.insert(sid.id()).second) {
            const SearchNode &n = space.get_node(sid);
            if (defer == Defer::LOCAL) {
                Key key = make_key(n.h, n.g, created);
                key[0] += defer_slack;
                key[1] = 1;
                open.push(created, key, Entry{sid, true});
            }
            else {
                deferred.push(0, Key{n.h, 0, created, n.g}, Entry{sid, true});
            }
        }
    }

    if (num_solutions > 0) {
        cout << "Search space exhausted under the cost bound: the last plan is optimal "
                "for the searched (possibly pruned) space." << endl;
        cout << "Total time: " << double(clock() - timer_start) / CLOCKS_PER_SEC << endl;
        return utils::ExitCode::SUCCESS;
    }

    print_no_solution_found(timer_start);
    return utils::ExitCode::SEARCH_UNSOLVABLE;
}

template <class PackedStateT>
void CreationAwareSearch<PackedStateT>::print_statistics() const
{
    statistics.print_detailed_statistics();
    space.print_statistics();
    cout << "Creation-aware search: max created objects in an expanded state: "
         << max_created_expanded << endl;
    cout << "Creation-aware search: final creation bound: " << (bounded ? bound : -1)
         << ", bound raises: " << num_bound_raises << ", parked states: " << num_parked << endl;
    cout << "Creation-aware search: deferred creation expansions: " << num_deferred_expansions
         << endl;
    cout << "Creation-aware search: solutions: " << num_solutions
         << ", pruned by cost bound: " << num_cost_pruned << endl;
}

// explicit template instantiations
template class CreationAwareSearch<SparsePackedState>;
