#include "portfolio_search.h"

#include "search_factory.h"

#include "../heuristics/heuristic.h"
#include "../heuristics/heuristic_factory.h"

#include <iostream>
#include <sstream>

using namespace std;

const vector<PortfolioSearch::Component> &PortfolioSearch::components() {
    static const vector<pair<string, string>> sig = {
        {"nov-oc", "skip"}, {"nov-oc-tiebreak", "sig"}, {"nov-oc-sig-atoms", "single"}};
    auto with = [](vector<pair<string, string>> base,
                   const vector<pair<string, string>> &extra) {
        base.insert(base.end(), extra.begin(), extra.end());
        return base;
    };
    static const vector<Component> all = {
        {"lazy-po-ff", "lazy-po", "ff", {}},
        {"lazy-po-add", "lazy-po", "add", {}},
        {"bfws2-sig", "bfws2", "goalcount", sig},
        {"bfws1-sig", "bfws1", "goalcount",
         {{"nov-oc", "sig"}, {"nov-oc-sig-atoms", "single"}}},
        {"bfws2-class-sig", "bfws2", "goalcount",
         {{"nov-oc", "class"}, {"nov-oc-tiebreak", "sig"}, {"nov-oc-sig-atoms", "single"}}},
        {"bfws2-ff", "bfws2", "ff", with(sig, {{"p1-key", "w,h,g"}})},
        {"bfws2-ff-po", "bfws2", "ff", with(sig, {{"p1-key", "w,p,h,g"}})},
        {"bfws2-ff-dq", "bfws2", "ff", with(sig, {{"p1-key", "w,h,g"}, {"p1-dq", "1"}})},
        {"alt-bfws1-ff", "alt-bfws1", "ff", sig},
        {"alt-bfws2-ff", "alt-bfws2", "ff", sig},
        {"alt-bfws1-add", "alt-bfws1", "add", sig},
        {"alt-bfws2-add", "alt-bfws2", "add", sig},
    };
    return all;
}

utils::ExitCode PortfolioSearch::search(const Task &task, SuccessorGenerator &generator,
                                        Heuristic &) {
    const double total = Options::param_int("p1-time", 60);
    const string spec = Options::param("p1-portfolio", default_schedule());
    vector<pair<const Component *, double>> schedule;
    stringstream entries(spec);
    string entry;
    while (getline(entries, entry, ',')) {
        const size_t colon = entry.find(':');
        const string name = entry.substr(0, colon);
        const double share = colon == string::npos ? 1.0 : stod(entry.substr(colon + 1));
        const Component *component = nullptr;
        for (const Component &c : components())
            if (c.name == name) component = &c;
        if (!component) {
            cerr << "Unknown portfolio component '" << name << "'. Components:";
            for (const Component &c : components()) cerr << " " << c.name;
            cerr << endl;
            exit(-1);
        }
        schedule.emplace_back(component, share);
    }
    cout << "Sequential portfolio " << spec << " with a budget of " << total << "s" << endl;

    utils::ExitCode result = utils::ExitCode::SEARCH_UNSOLVED_INCOMPLETE;
    for (size_t i = 0; i < schedule.size(); ++i) {
        const Component &c = *schedule[i].first;
        const bool last = (i + 1 == schedule.size());
        const double now = double(clock()) / CLOCKS_PER_SEC;
        if (last) clear_deadline();
        else set_deadline(now + schedule[i].second * total);
        cout << "Portfolio component " << c.name << " starts at " << now << "s" << endl;

        // The settings of the component, restored afterwards.
        vector<pair<string, pair<bool, string>>> saved;
        for (const auto &kv : c.params) {
            saved.push_back({kv.first, {Options::has_param(kv.first), Options::param(kv.first)}});
            Options::set_param(kv.first, kv.second);
        }
        Options component_options = options;
        component_options.set_evaluator(c.evaluator);
        component_options.set_search_engine(c.search);

        // Free the previous component before the new one allocates.
        last_engine.reset();
        last_heuristic.reset();
        last_heuristic.reset(HeuristicFactory::create(component_options, task));
        last_engine.reset(SearchFactory::create(component_options, c.search));
        result = last_engine->search(task, generator, *last_heuristic);

        for (const auto &s : saved) {
            if (s.second.first) Options::set_param(s.first, s.second.second);
            else Options::erase_param(s.first);
        }
        if (result == utils::ExitCode::SUCCESS) {
            cout << "Portfolio component " << c.name << " found the plan" << endl;
            break;
        }
        cout << "Portfolio component " << c.name << " ended without a plan" << endl;
    }
    clear_deadline();
    return result;
}

void PortfolioSearch::print_statistics() const {
    if (last_engine) last_engine->print_statistics();
    if (last_heuristic) last_heuristic->print_statistics();
}
