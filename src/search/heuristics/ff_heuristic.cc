#include "ff_heuristic.h"

#include "utils.h"

#include "../datalog/datalog.h"
#include "../datalog/skolem.h"
#include "../options.h"

#include "../datalog/annotations/annotation.h"


using namespace std;

class FFAnnotation : public datalog::Annotation {
    int rule_schema;
    std::vector<GroundAction> &pi_ff;

public:
    FFAnnotation(int rule_schema, std::vector<GroundAction> &pi_ff) : rule_schema(rule_schema),
                                                                      pi_ff(pi_ff) {}

    void execute(int head,
                 const datalog::Datalog &datalog) override {
        std::vector<int> parameters = datalog.extract_variable_instantiation_from_rule(head);

        GroundAction a(make_pair(rule_schema, parameters));
        pi_ff.push_back(a);
    }

    bool operator==(const Annotation &other) override {
        const FFAnnotation* other_ff = dynamic_cast<const FFAnnotation*>(&other);
        if (!other_ff) return false;
        return ((this->rule_schema != other_ff->rule_schema) and (&pi_ff == &other_ff->pi_ff));
    }
};



FFHeuristic::FFHeuristic(const Task &task, DatalogTransformationOptions opts) :
    datalog(initialize_datalog(task, get_annotation_generator(), opts)),
    // Cost-only queue order: the relaxed plan depends on achiever
    // tie-breaking, which the outside-cost order would change.
    grounder(datalog, datalog::H_ADD, false) {}

int FFHeuristic::compute_heuristic(const DBState &s, const Task &task) {
    pi_ff.clear();
    last_plan_creates_objects = true;
    if (task.is_goal((s))) return 0;

    std::vector<datalog::Fact> state_facts = get_datalog_facts_from_state(s, task);

    int h_add = grounder.ground(datalog, state_facts, datalog.get_goal_atom_idx());
    if (h_add == std::numeric_limits<int>::max() && grounder.has_skolem_width()) {
        // The Skolem-term bound is incomplete: retry with generic constants.
        for (const auto &r : datalog.get_rules())
            r->clean_up();
        pi_ff.clear();
        grounder.skolem_terms_enabled = false;
        state_facts = get_datalog_facts_from_state(s, task);
        h_add = grounder.ground(datalog, state_facts, datalog.get_goal_atom_idx());
        grounder.skolem_terms_enabled = true;
    }

    //grounder.print_statistics(datalog);

    static const int create_penalty = Options::param_int("p2-create-penalty", 0);
    int ff_cost = 0;
    last_plan_creates_objects = false;

    std::sort(pi_ff.begin(), pi_ff.end());
    pi_ff.erase(std::unique(pi_ff.begin(), pi_ff.end()), pi_ff.end());

    for (const auto &action : pi_ff) {
        const ActionSchema &schema = task.get_action_schema_by_index(action.first);
        ff_cost += schema.get_cost();
        if (!schema.get_fresh_variables().empty()) {
            ff_cost += create_penalty;
            last_plan_creates_objects = true;
        }
    }
    static const bool dump_rp = Options::param_bool("p2-dump-rp");
    static int dumps = 0;
    if (dump_rp && dumps++ < Options::param_int("p2-dump-rp-n", 1)) {
        for (const auto &action : pi_ff) {
            std::cout << "RP " << task.get_action_schema_by_index(action.first).get_name();
            for (int o : action.second)
                std::cout << ' ' << (datalog::Skolem::is_skolem(o) ? datalog::Skolem::name(o, task)
                                     : o < int(task.objects.size()) ? task.objects[o].get_name()
                                     : "new" + std::to_string(o));
            std::cout << " [" << task.get_action_schema_by_index(action.first).get_cost() << "]\n";
        }
    }

    if (dump_rp && dumps <= 1 && Options::param_bool("p2-dump-facts")) {
        for (const auto &f : datalog.get_facts()) {
            std::cout << "FACT c=" << f.get_cost() << " ";
            datalog.output_fact(f);
            std::cout << "\n";
        }
        datalog.output_rules();
        for (const auto &r : datalog.get_rules()) { std::cout << "VT rule " << r->get_index() << " ann=" << r->has_annotation() << "\n"; r->output_variable_table(); }
    }
    // ground() itself truncates the facts to the persistent base.
    for (const auto &r : datalog.get_rules())
        r->clean_up();
    if (h_add == std::numeric_limits<int>::max())
        return UNSOLVABLE_STATE;

    useful_atoms = datalog.get_useful_atoms();

    return ff_cost;

}

datalog::AnnotationGenerator FFHeuristic::get_annotation_generator() {
    datalog::AnnotationGenerator annotation_generator = [&](int action_schema_id, const Task &task) -> unique_ptr<datalog::Annotation> {
        // TODO Replace this check with enum
        if (action_schema_id < 0)
            return nullptr;
        return make_unique<FFAnnotation>(action_schema_id, pi_ff);
    };
    return annotation_generator;
}

