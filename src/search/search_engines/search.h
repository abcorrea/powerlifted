#ifndef SEARCH_SEARCH_H
#define SEARCH_SEARCH_H

#include "../search_statistics.h"
#include "../structures.h"
#include "../utils/system.h"

#include <ctime>
#include <utility>
#include <vector>
#include <map>

// Forward declarations
class SuccessorGenerator;
class Heuristic;
class Task;
class DBState;
class SearchNode;
template <typename StateT> class SearchSpace;

class SearchBase {

public:
    SearchBase() = default;
    virtual ~SearchBase() = default;

    virtual utils::ExitCode search(const Task &task,
                       SuccessorGenerator &generator,
                       Heuristic &heuristic) = 0;

    virtual void print_statistics() const = 0;

    /*
     * Optional CPU-time deadline (process CPU seconds) for engines that are
     * run as a component of a portfolio: such an engine returns
     * SEARCH_UNSOLVED_INCOMPLETE once time_up() holds. No deadline is set by
     * default, and then time_up() is always false.
     */
    static void set_deadline(double cpu_seconds) { deadline = cpu_seconds; }
    static void clear_deadline() { deadline = -1; }
    static bool time_up() {
        return deadline >= 0 && double(clock()) / CLOCKS_PER_SEC >= deadline;
    }

    template <class PackedStateT>
    bool check_goal(const Task &task,
                    const SuccessorGenerator &generator,
                    clock_t timer_start,
                    const DBState &state,
                    const SearchNode &node,
                    const SearchSpace<PackedStateT> &space) const;

protected:
    static double deadline;

    SearchStatistics statistics;


    static bool is_useful_operator(
        const Task &task,
        const DBState &state,
        const std::vector<std::vector<GroundAtom>> &useful_atoms);

};

#endif //SEARCH_SEARCH_H
