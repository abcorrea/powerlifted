#ifndef SEARCH_HEURISTICS_FF_HEURISTIC_H_
#define SEARCH_HEURISTICS_FF_HEURISTIC_H_

#include "heuristic.h"
#include "datalog_transformation_options.h"

#include "../action.h"
#include "../task.h"

#include "../datalog/grounder/weighted_grounder.h"

using GroundAction = std::pair<int, std::vector<int>>;


class FFHeuristic : public Heuristic{

    datalog::Datalog datalog;
    datalog::WeightedGrounder grounder;

    std::vector<GroundAction> pi_ff;

    datalog::AnnotationGenerator get_annotation_generator();

public:
    FFHeuristic(const Task &task) : FFHeuristic(task, DatalogTransformationOptions()) {}

    FFHeuristic(const Task &task, DatalogTransformationOptions opts);

    int compute_heuristic(const DBState &s, const Task &task) override;

    void print_statistics() const override {
        std::cout << "Total atoms produced by grounder: "
                  << grounder.get_cumulative_atoms_produced() << std::endl;
        std::cout << "Total queue pushes by grounder: "
                  << grounder.get_cumulative_queue_pushes() << std::endl;
        grounder.print_chase_statistics();
    }
};

#endif //SEARCH_HEURISTICS_FF_HEURISTIC_H_
