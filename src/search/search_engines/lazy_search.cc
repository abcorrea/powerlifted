#include "lazy_search.h"

#include "search.h"
#include "utils.h"

#include "../action.h"
#include "../datalog/skolem.h"
#include "../task.h"
#include "../options.h"

#include "../heuristics/heuristic.h"
#include "../open_lists/greedy_open_list.h"
#include "../states/sparse_states.h"

#include "../successor_generators/successor_generator.h"

#include <algorithm>
#include <iostream>
#include <map>
#include <queue>
#include <vector>

using namespace std;

template <class PackedStateT>
utils::ExitCode LazySearch<PackedStateT>::search(const Task &task,
                                                            SuccessorGenerator &generator,
                                                            Heuristic &heuristic)
{
    cout << "Starting greedy best first search" << endl;
    clock_t timer_start = clock();
    const auto action_schemas = task.get_action_schemas();
    StatePackerT packer(task);

    GreedyOpenList preferred_open_list;
    GreedyOpenList regular_open_list;

    //cout << "@ Initial state: \n\t";
    //task.dump_state(task.initial_state);

    SearchNode& root_node = space.insert_or_get_previous_node(packer.pack(task.initial_state), LiftedOperatorId::no_operator, StateID::no_state);
    heuristic_layer = heuristic.compute_heuristic(task.initial_state, task);
    root_node.open(0, heuristic_layer);
    if (heuristic_layer == UNSOLVABLE_STATE) {
        cerr << "Initial state is unsolvable!" << endl;
        exit(1);
    }
    statistics.inc_evaluations();
    cout << "Initial heuristic value " << heuristic_layer << endl;
    statistics.report_f_value_progress(heuristic_layer);
    regular_open_list.do_insertion(root_node.state_id, make_pair(heuristic_layer, 0));

    if (check_goal(task, generator, timer_start, task.initial_state, root_node, space)) return utils::ExitCode::SUCCESS;

    /*
     * Creation-aware successor handling (off by default):
     * --param p2-defer-create=1  when the relaxed plan of the expanded state
     *     creates no object, its object-creating successors are not
     *     generated. The state is remembered and those successors are
     *     generated once both open lists run empty, so nothing is lost.
     * --param p2-eager-create=1  object-creating successors are evaluated
     *     when they are generated and queued with their own heuristic value
     *     instead of their parent's: all creations of a state look alike to
     *     the lazy search, which otherwise walks through them blindly.
     */
    static const bool defer_create = Options::param_bool("p2-defer-create");
    static const bool eager_create = Options::param_bool("p2-eager-create");
    std::vector<StateID> deferred;
    std::vector<std::pair<StateID, bool>> eager_children;
    while (true) {
        if (regular_open_list.empty() and preferred_open_list.empty()) {
            if (deferred.empty()) break;
            // Fallback: generate the creations that were held back.
            for (StateID did : deferred) {
                SearchNode &dnode = space.get_node(did);
                DBState dstate = packer.unpack(space.get_state(did));
                int dg = dnode.g;
                int dh = dnode.h;
                const auto ops = generator.get_applicable_actions(action_schemas, dstate);
                for (const LiftedOperatorId &op_id : ops) {
                    const auto &action = action_schemas[op_id.get_index()];
                    if (action.get_fresh_variables().empty()) continue;
                    statistics.inc_generated();
                    DBState s = generator.generate_successor(op_id, action, dstate);
                    auto &child_node = space.insert_or_get_previous_node(packer.pack(s), op_id, did);
                    if (child_node.status == SearchNode::Status::NEW) {
                        child_node.open(dg + action.get_cost(), dh);
                        regular_open_list.do_insertion(child_node.state_id,
                                                       make_pair(dh, dg + action.get_cost()));
                    }
                }
            }
            deferred.clear();
            continue;
        }
        StateID sid = get_top_node(preferred_open_list, regular_open_list); //regular_open_list.remove_min();
        SearchNode &node = space.get_node(sid);
        DBState state = packer.unpack(space.get_state(sid));
        if (node.status == SearchNode::Status::CLOSED) {
            continue;
        }
        node.close();
        if (time_up()) {
            print_no_solution_found(timer_start);
            return utils::ExitCode::SEARCH_UNSOLVED_INCOMPLETE;
        }
        int h = heuristic.compute_heuristic(state, task);
        statistics.inc_evaluations();
        statistics.inc_evaluated_states();
        if (h == UNSOLVABLE_STATE) {
            statistics.inc_dead_ends();
            statistics.inc_pruned_states();
            node.mark_as_unsolvable();
            continue;
        }
        int g = node.g;
        node.update_h(h);
        statistics.report_f_value_progress(h); // In GBFS f = h.
        statistics.inc_expanded();

        if (h < heuristic_layer) {
            heuristic_layer = h;
            boost_priority_preferred();
            cout << "New heuristic value expanded: h=" << h
                 << " [expansions: " << statistics.get_expanded()
                 << ", evaluations: " << statistics.get_evaluations()
                 << ", generations: " << statistics.get_generated()
                 << ", time: " << double(clock() - timer_start) / CLOCKS_PER_SEC << "]" << '\n';
        }
        assert(sid.id() >= 0 && (unsigned) sid.id() < space.size());

        if (check_goal(task, generator, timer_start, state, node, space)) return utils::ExitCode::SUCCESS;

        const auto applicable = generator.get_applicable_actions(action_schemas, state);
        const bool hold_back_creations = defer_create && !heuristic.last_plan_creates_objects;
        if (hold_back_creations) deferred.push_back(sid);
        eager_children.clear();

        for (const LiftedOperatorId& op_id:applicable) {
            const auto &action = action_schemas[op_id.get_index()];
            const bool creates = !action.get_fresh_variables().empty();
            if (creates && hold_back_creations) continue;
            statistics.inc_generated();
            DBState s = generator.generate_successor(op_id, action, state);
            int dist = g + action.get_cost();
            auto &child_node =
                space.insert_or_get_previous_node(packer.pack(s), op_id, node.state_id);
            bool is_preferred = is_useful_operator(task, s, heuristic.get_useful_atoms());
            if (!is_preferred && datalog::Skolem::active()) {
                // Useful atoms over objects that the relaxed plan creates.
                is_preferred = datalog::Skolem::achieves_useful_atom(
                    task, s, op_id, heuristic.get_useful_atoms());
            }
            if (creates && eager_create && child_node.status==SearchNode::Status::NEW) {
                // Evaluated after the loop: evaluating now would replace the
                // useful atoms that the preferred-operator test reads.
                child_node.open(dist, h);
                eager_children.emplace_back(child_node.state_id, is_preferred);
                continue;
            }
            if (child_node.status==SearchNode::Status::NEW) {
                // Inserted for the first time in the map
                child_node.open(dist, h);
                if (check_goal(task, generator, timer_start, state, node, space))
                    return utils::ExitCode::SUCCESS;

                if (all_operators_preferred or is_preferred) {
                    preferred_open_list.do_insertion(child_node.state_id, make_pair(h, dist));
                } else if (not is_preferred and not prune_relaxed_useless_operators) {
                    regular_open_list.do_insertion(child_node.state_id, make_pair(h, dist));
                }
            } else {
                if (dist < child_node.g) {
                    child_node.open(dist, h); // Reopening
                    statistics.inc_reopened();
                    if (all_operators_preferred or is_preferred) {
                        preferred_open_list.do_insertion(child_node.state_id, make_pair(h, dist));
                    } else if (not is_preferred and not prune_relaxed_useless_operators) {
                        regular_open_list.do_insertion(child_node.state_id, make_pair(h, dist));
                    }
                }
            }
        }
        for (const auto &child : eager_children) {
            DBState cs = packer.unpack(space.get_state(child.first));
            int ch = heuristic.compute_heuristic(cs, task);
            statistics.inc_evaluations();
            SearchNode &cnode = space.get_node(child.first);
            if (ch == UNSOLVABLE_STATE) {
                statistics.inc_dead_ends();
                cnode.mark_as_unsolvable();
                continue;
            }
            // A creation that lowers the heuristic value is as good as a
            // preferred operator (the relaxed plan may name another, equally
            // generic, instantiation of the creating schema).
            if (all_operators_preferred or child.second or ch < h) {
                preferred_open_list.do_insertion(child.first, make_pair(ch, cnode.g));
            } else if (not prune_relaxed_useless_operators) {
                regular_open_list.do_insertion(child.first, make_pair(ch, cnode.g));
            }
        }
    }

    print_no_solution_found(timer_start);

    return utils::ExitCode::SEARCH_UNSOLVABLE;
}

template <class PackedStateT>
void LazySearch<PackedStateT>::print_statistics() const {
    statistics.print_detailed_statistics();
    space.print_statistics();
}


// explicit template instantiations
template class LazySearch<SparsePackedState>;