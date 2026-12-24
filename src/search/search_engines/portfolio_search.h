#ifndef SEARCH_SEARCH_ENGINES_PORTFOLIO_SEARCH_H_
#define SEARCH_SEARCH_ENGINES_PORTFOLIO_SEARCH_H_

#include "search.h"

#include "../options.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

/*
 * Sequential portfolio in one process ("-s p1-portfolio"; the "-e"
 * evaluator is ignored). The components run one after the other on the same
 * task and successor generator; a component that does not find a plan
 * within its share of the time budget is destroyed (its search space is
 * freed) and the next one starts from scratch. The last component runs
 * without a deadline.
 *
 *   --param p1-time=T      total budget in CPU seconds (default 60). It
 *                          should match the external time limit.
 *   --param p1-portfolio=NAME:SHARE,NAME:SHARE,...
 *                          schedule; SHARE is a fraction of p1-time (the
 *                          share of the last component is ignored).
 *                          Default: see PortfolioSearch::default_schedule.
 *
 * Component names (PortfolioSearch::components): each is a search engine,
 * an evaluator and a list of --param settings that are in force only while
 * the component runs. Params given on the command line that a component does
 * not set itself (e.g. sym-canonical, w1_skolem_depth) apply to all
 * components.
 */
class PortfolioSearch : public SearchBase {
public:
    struct Component {
        std::string name;
        std::string search;
        std::string evaluator;
        std::vector<std::pair<std::string, std::string>> params;
    };

    explicit PortfolioSearch(const Options &opt) : options(opt) {}

    utils::ExitCode search(const Task &task, SuccessorGenerator &generator,
                           Heuristic &heuristic) override;

    void print_statistics() const override;

    static const std::vector<Component> &components();
    static const char *default_schedule() { return "alt-bfws2-add:0.1,bfws2-sig:0.65,bfws2-class-sig:1"; }

private:
    Options options;
    std::unique_ptr<SearchBase> last_engine;
    std::unique_ptr<Heuristic> last_heuristic;
};

#endif  // SEARCH_SEARCH_ENGINES_PORTFOLIO_SEARCH_H_
