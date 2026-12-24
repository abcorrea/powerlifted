#include "best_first_width_search.h"
#include "search.h"
#include "utils.h"

#include "../open_lists/tiebreaking_open_list.h"

#include "../heuristics/ff_heuristic.h"

#include "../novelty/object_creation_novelty.h"

#include "../states/sparse_states.h"

#include "../parallel_hashmap/phmap.h"
#include "../successor_generators/successor_generator.h"

#include <iostream>
#include <vector>


using namespace std;

template<class PackedStateT>
BestFirstWidthSearch<PackedStateT>::BestFirstWidthSearch(int width,
                                                         const Options &opt,
                                                         int method) : width(width),
                                                                             method(method),
                                                                             full_novelty_check(opt.use_full_novelty_check()),
                                                                             early_stop(opt.get_novelty_early_stop()) {
    if ((method == StandardNovelty::IW) || (method == StandardNovelty::IW_G)) {
        prune_states = true;
    }
    else {
        prune_states = false;
    }
    if (method == StandardNovelty::R_X) {
        std::cout << "Using version with R-X" << std::endl;
    }
}


template <class PackedStateT>
utils::ExitCode BestFirstWidthSearch<PackedStateT>::search(const Task &task,
                                                           SuccessorGenerator &generator,
                                                           Heuristic &heuristic)
{
    cout << "Starting BFWS" << endl;
    clock_t timer_start = clock();
    const auto action_schemas = task.get_action_schemas();
    StatePackerT packer(task);

    Goalcount gc;

    size_t number_goal_conditions = task.get_goal().goal.size() + task.get_goal().positive_nullary_goals.size() + task.get_goal().negative_nullary_goals.size();
    size_t number_relevant_atoms;

    if (method == StandardNovelty::R_X) {
        atom_counter = initialize_counter_with_useful_atoms(task);
        number_relevant_atoms = atom_counter.get_total_number_of_atoms();
    }
    else {
        atom_counter = initialize_counter_with_gc(task);
        number_relevant_atoms = 0;
    }

    // We use a GreedyOpenList (ordered by the novelty value) for now. This is done to make the
    // search algorithm complete.
    TieBreakingOpenList queue;

    phmap::flat_hash_map<int, NodeNovelty> map_state_to_evaluators;

    SearchNode& root_node = space.insert_or_get_previous_node(packer.pack(task.initial_state),
        LiftedOperatorId::no_operator, StateID::no_state);
    utils::Timer t;

    StandardNovelty novelty_evaluator(task, number_goal_conditions, number_relevant_atoms, width);

    int gc_h0 = gc.compute_heuristic(task.initial_state, task);

    int unachieved_atoms_s0 = 0;
    if (method == StandardNovelty::R_X)
        unachieved_atoms_s0 = atom_counter.count_unachieved_atoms(task.initial_state, task);

    // Novelty over abstractions of created objects ("--param nov-oc=..."),
    // used instead of the standard evaluator. It needs to know, for each
    // state, the classes of its created objects ("creation sequence").
    std::unique_ptr<ObjectCreationNovelty> oc_novelty;
    std::unique_ptr<ObjectCreationNovelty> oc_tiebreak;
    phmap::flat_hash_map<int, int> oc_sequence_of_state;
    if (ObjectCreationNovelty::is_enabled()) {
        oc_novelty = std::make_unique<ObjectCreationNovelty>(task, width);
        oc_sequence_of_state.insert({root_node.state_id.id(), oc_novelty->root_sequence()});
        if (Options::has_param("nov-oc-tiebreak")) {
            oc_tiebreak = std::make_unique<ObjectCreationNovelty>(
                task, Options::param_int("nov-oc-tiebreak-width", 1),
                Options::param("nov-oc-tiebreak"), oc_novelty.get());
        }
    }
    // Open list key: with a tie-breaking evaluator the primary novelty is
    // refined by the secondary one (both are in 1..3 for non-goal states).
    auto oc_queue_novelty = [](int primary, int secondary) { return 4 * primary + secondary; };
    int tiebreak_value = 0;

    int novelty_value;
    if (oc_novelty)
        novelty_value = oc_novelty->compute_novelty(task.initial_state, oc_novelty->root_sequence(),
                                                    gc_h0, unachieved_atoms_s0);
    else
        novelty_value = novelty_evaluator.compute_novelty(task, task.initial_state, gc_h0, unachieved_atoms_s0);
    if (oc_tiebreak)
        tiebreak_value = oc_tiebreak->compute_novelty(task.initial_state, oc_novelty->root_sequence(),
                                                      gc_h0, unachieved_atoms_s0);

    root_node.open(0, novelty_value);

    statistics.inc_evaluations();
    cout << "Initial heuristic value " << heuristic_layer << endl;
    statistics.report_f_value_progress(heuristic_layer);
    queue.do_insertion(root_node.state_id,
                       {oc_tiebreak ? oc_queue_novelty(novelty_value, tiebreak_value) : novelty_value,
                        gc_h0,
                        0});

    map_state_to_evaluators.insert({root_node.state_id.id(), NodeNovelty(gc_h0, unachieved_atoms_s0)});

    if (check_goal(task, generator, timer_start, task.initial_state, root_node, space)) return utils::ExitCode::SUCCESS;

    while (not queue.empty()) {
        StateID sid = queue.remove_min();
        SearchNode &node = space.get_node(sid);
        int g = node.g;
        if (node.status == SearchNode::Status::CLOSED) {
            continue;
        }
        node.close();
        statistics.report_f_value_progress(g); // In GBFS f = h.
        statistics.inc_expanded();

        assert(sid.id() >= 0 && (unsigned) sid.id() < space.size());

        DBState state = packer.unpack(space.get_state(sid));
        //if (check_goal(task, generator, timer_start, state, node, space)) return utils::ExitCode::SUCCESS;

        int unsatisfied_goal_parent = map_state_to_evaluators.at(sid.id()).unsatisfied_goals;
        int unsatisfied_relevant_atoms_parent = map_state_to_evaluators.at(sid.id()).unsatisfied_relevant_atoms;

        const auto applicable = generator.get_applicable_actions(action_schemas, state);
        statistics.inc_generated(applicable.size());

        int oc_sequence_parent = oc_novelty ? oc_sequence_of_state.at(sid.id()) : 0;

        for (const LiftedOperatorId& op_id:applicable) {
            const auto &action = action_schemas[op_id.get_index()];
            DBState s = generator.generate_successor(op_id, action, state);
            auto& child_node = space.insert_or_get_previous_node(packer.pack(s), op_id, node.state_id);
            if (child_node.status != SearchNode::Status::NEW)
                continue;

            int dist = g + action.get_cost();
            int unsatisfied_goals = gc.compute_heuristic(s, task);
            int unsatisfied_relevant_atoms = 0;

            if (method == StandardNovelty::IW) {
                unsatisfied_relevant_atoms = 0;
                // Important is to make it constant different than 0, otherwise the novelty will
                // be 0 because of the goal detection in the evaluator.
                unsatisfied_goals = 1;
            }
            if (method == StandardNovelty::R_X)
                unsatisfied_relevant_atoms = atom_counter.count_unachieved_atoms(s, task);

            if (oc_novelty) {
                int oc_sequence = oc_novelty->child_sequence(oc_sequence_parent, action);
                oc_sequence_of_state.insert({child_node.state_id.id(), oc_sequence});
                bool lazy_check = !full_novelty_check
                    and (unsatisfied_goals == unsatisfied_goal_parent)
                    and (unsatisfied_relevant_atoms == unsatisfied_relevant_atoms_parent)
                    and action.get_fresh_variables().empty();
                novelty_value = oc_novelty->compute_novelty(
                    s, oc_sequence, unsatisfied_goals, unsatisfied_relevant_atoms,
                    lazy_check ? &generator.get_added_atoms() : nullptr);
                if (oc_tiebreak)
                    tiebreak_value = oc_tiebreak->compute_novelty(
                        s, oc_sequence, unsatisfied_goals, unsatisfied_relevant_atoms,
                        lazy_check ? &generator.get_added_atoms() : nullptr);
            }
            else if (!full_novelty_check and (unsatisfied_goals == unsatisfied_goal_parent) and (unsatisfied_relevant_atoms == unsatisfied_relevant_atoms_parent)) {
                novelty_value = novelty_evaluator.compute_novelty_from_operator(task,
                                                                                s,
                                                                                unsatisfied_goals,
                                                                                unsatisfied_relevant_atoms,
                                                                                generator.get_added_atoms());
            }
            else {
                novelty_value = novelty_evaluator.compute_novelty(task,
                                                                  s,
                                                                  unsatisfied_goals,
                                                                  unsatisfied_relevant_atoms);

            }

            statistics.inc_evaluations();
            statistics.inc_evaluated_states();

            if ((prune_states) and (novelty_value == StandardNovelty::NOVELTY_GREATER_THAN_TWO))
                continue;

            child_node.open(dist, novelty_value);
            if (check_goal(task, generator, timer_start, s, child_node, space)) return utils::ExitCode::SUCCESS;
            queue.do_insertion(child_node.state_id,
                               {oc_tiebreak ? oc_queue_novelty(novelty_value, tiebreak_value) : novelty_value,
                                unsatisfied_goals, dist});
            map_state_to_evaluators.insert({child_node.state_id.id(), NodeNovelty(unsatisfied_goals, unsatisfied_relevant_atoms)});
        }
    }

    print_no_solution_found(timer_start);
    if (oc_novelty) oc_novelty->print_statistics();

    if (prune_states)
        return utils::ExitCode::SEARCH_UNSOLVED_INCOMPLETE;
    return utils::ExitCode::SEARCH_UNSOLVABLE;
}

template <class PackedStateT>
void BestFirstWidthSearch<PackedStateT>::print_statistics() const {
    statistics.print_detailed_statistics();
    space.print_statistics();
}

template<class PackedStateT>
AtomCounter BestFirstWidthSearch<PackedStateT>::initialize_counter_with_gc(const Task &task) {
    std::vector<std::vector<GroundAtom>> atoms(task.initial_state.get_relations().size(), std::vector<GroundAtom>());
    std::unordered_set<int> positive = task.get_goal().positive_nullary_goals;
    std::unordered_set<int> negative = task.get_goal().negative_nullary_goals;

     for (const AtomicGoal &atomic_goal : task.get_goal().goal) {
         size_t pred_idx = atomic_goal.get_predicate_index();
         if (task.predicates[pred_idx].isStaticPredicate())
             continue;
         atoms[pred_idx].push_back(atomic_goal.get_arguments());
     }

    return AtomCounter(atoms, positive, negative);
}


template<class PackedStateT>
AtomCounter BestFirstWidthSearch<PackedStateT>::initialize_counter_with_useful_atoms(const Task &task) {
    std::vector<std::vector<GroundAtom>> atoms(task.initial_state.get_relations().size(), std::vector<GroundAtom>());
    std::unordered_set<int> positive = task.get_goal().positive_nullary_goals;
    std::unordered_set<int> negative = task.get_goal().negative_nullary_goals;

    FFHeuristic delete_free_h(task);

    int h = delete_free_h.compute_heuristic(task.initial_state, task);
    std::cout << "Initial h-add value of the task: " << h << std::endl;

    std::vector<bool> useful_nullary = delete_free_h.get_useful_nullary_atoms();
    for (size_t i = 0; i < useful_nullary.size(); ++i) {
        if (useful_nullary[i]) {
            positive.insert(i);
        }
    }

    const std::vector<std::vector<GroundAtom>> &useful_atoms = delete_free_h.get_useful_atoms();
    int pred_idx = 0;
    for (const auto &entry : useful_atoms) {
        if (task.predicates[pred_idx].isStaticPredicate()) {
            ++pred_idx;
            continue;
        }
        for (const GroundAtom &atom : entry) {
            atoms[pred_idx].push_back(atom);
        }
        ++pred_idx;
    }

    return AtomCounter(atoms, positive, negative);
}

// explicit template instantiations
template class BestFirstWidthSearch<SparsePackedState>;
