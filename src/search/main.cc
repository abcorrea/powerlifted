#include "options.h"
#include "parser.h"
#include "plan_manager.h"
#include "task.h"

#include "heuristics/heuristic.h"
#include "heuristics/heuristic_factory.h"
#include "search_engines/search.h"
#include "search_engines/search_factory.h"
#include "successor_generators/successor_generator.h"
#include "successor_generators/fresh_object_pruning.h"
#include "successor_generators/successor_generator_factory.h"
#include "symmetry/canonicalizer.h"
#include "symmetry/garbage.h"
#include "utils/system.h"

#include <iostream>
#include <memory>
#include <set>

using namespace std;
using namespace utils;

int main(int argc, char *argv[])
{
    cout << "Initializing planner" << endl;

    Options opt(argc, argv);

    ifstream task_file(opt.get_filename());
    if (!task_file) {
        cerr << "Error opening the task file: " << opt.get_filename() << endl;
        exit_with(utils::ExitCode::SEARCH_INPUT_ERROR);
    }

    cout << "Reading task description file." << endl;
    cin.rdbuf(task_file.rdbuf());

    // Parse file
    string domain_name, task_name;
    cin >> domain_name >> task_name;
    Task task(domain_name, task_name);
    cout << task.get_domain_name() << " " << task.get_task_name() << endl;

    bool parsed = parse(task, task_file);
    if (!parsed) {
        cerr << "Parser failed." << endl;
        exit_with(utils::ExitCode::SEARCH_INPUT_ERROR);
    }

    /*
      We check here that if the task has object creation effects, then the configuration
      used actually supports it.
     */
    if (task.has_object_creation()) {
        bool unsupported_features = false;
        std::set<std::string> OBJ_CREATION_SEARCH = {
            "astar", "bfs", "bfws1", "bfws2", "iw1", "iw2", "gbfs", "lazy",
            "lazy-po", "lazy-prune",
            // R_x counters match Skolem positions (novelty/atom_counter.h);
            // alt-bfws* and dq-bfws* need a delete-relaxation evaluator.
            "bfws1-rx", "bfws2-rx", "dq-bfws1-rx", "dq-bfws2-rx", "alt-bfws1", "alt-bfws2",
            // Sequential portfolio of the above (search_engines/portfolio_search.h).
            "p1-portfolio",
            // Creation-aware engines (search_engines/creation_aware_search.h).
            "oc-gbfs", "ocb-gbfs", "ocb-gbfs-budget", "oct-gbfs", "ocw-gbfs",
            "ocs-gbfs", "ocs-gbfs-bias", "ocd-gbfs", "ocd-gbfs-stall", "ocd-gbfs-empty"};
        std::string search_engine = opt.get_search_engine();
        if (!OBJ_CREATION_SEARCH.count(search_engine)) {
            std::cerr << "ERROR: Search algorithm " << search_engine
                      << " does not support object creation." << std::endl;
            std::cerr << "Search engines supporting object creation:" << std::endl;
            for (const string &s : OBJ_CREATION_SEARCH) {
                std::cerr << "\t- " << s << std::endl;
            }
            unsupported_features = true;
        }
        std::set<std::string> OBJ_CREATION_EVALUATOR = {
            "blind", "goalcount", "add", "ff", "hmax", "rff"};
        std::string evaluator = opt.get_evaluator();
        if (!OBJ_CREATION_EVALUATOR.count(evaluator)) {
            std::cerr << "ERROR: Evaluator/heuristic " << evaluator
                      << " does not support object creation." << std::endl;
            std::cerr << "Heuristics/evaluators supporting object creation:" << std::endl;
            for (const string &s : OBJ_CREATION_EVALUATOR) {
                std::cerr << "\t- " << s << std::endl;
            }
            unsupported_features = true;
        }
        std::set<std::string> OBJ_CREATION_SUCCESSOR = {
            "full_reducer", "join", "ordered_join", "random_join", "yannakakis"};
        std::string successor_generator = opt.get_successor_generator();
        if (!OBJ_CREATION_SUCCESSOR.count(successor_generator)) {
            std::cerr << "ERROR: Successor generator " << successor_generator
                      << " does not support object creation." << std::endl;
            std::cerr << "Successor generators supporting object creation:" << std::endl;
            for (const string &s : OBJ_CREATION_SUCCESSOR) {
                std::cerr << "\t- " << s << std::endl;
            }
            unsupported_features = true;
        }
        if (unsupported_features) {
            std::cerr << "ABORTING: Some of the used features do not support object creation."
                      << std::endl;
            exit_with(utils::ExitCode::SEARCH_UNSUPPORTED);
        }
    }

    if (symmetry::gc_enabled() && task.has_object_creation())
        symmetry::GarbageAnalysis(task).dump(task);

    cout << "IMPORTANT: Assuming that negative effects are always listed first. "
            "(This is guaranteed by the default translator.)"
         << endl;

    // Let's create a couple unique_ptr's that deal with mem allocation themselves
    std::unique_ptr<SearchBase> search(SearchFactory::create(opt, opt.get_search_engine()));
    std::unique_ptr<Heuristic> heuristic(HeuristicFactory::create(opt, task));
    std::unique_ptr<SuccessorGenerator> sgen(
        SuccessorGeneratorFactory::create(opt.get_successor_generator(), opt.get_seed(), task));

    if (Options::param_bool("oc_prune_fresh", false)) {
        // Redundant-creation pruning, see fresh_object_pruning.h.
        sgen.reset(new FreshObjectPruningGenerator(sgen.release(), task));
    }

    PlanManager::set_plan_filename(opt.get_plan_file());

    // Start search
    if (task.is_trivially_unsolvable()) {
        cout << "Problem goal was statically determined to be unsatisfiable." << endl;
        exit_with(utils::ExitCode::SEARCH_UNSOLVABLE);
    }

    try {
        auto exitcode = search->search(task, *sgen, *heuristic);
        search->print_statistics();
        heuristic->print_statistics();
        symmetry::print_statistics();
        utils::report_exit_code_reentrant(exitcode);
        return static_cast<int>(exitcode);
    }
    catch (const bad_alloc &ex) {
        // search->print_statistics();
        exit_with(utils::ExitCode::SEARCH_OUT_OF_MEMORY);
    }
}
