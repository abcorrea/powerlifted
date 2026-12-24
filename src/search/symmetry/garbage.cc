#include "garbage.h"

#include "../action_schema.h"
#include "../axiom.h"
#include "../options.h"
#include "../task.h"

#include <algorithm>
#include <iostream>

using namespace std;

namespace symmetry {

bool gc_enabled()
{
    static const bool enabled = Options::param_bool("p3-gc", false);
    return enabled;
}

namespace {
// Collect, for each variable of a rule, whether it is anchored and the mask
// of its positive birth literals.
struct RuleVariables {
    vector<char> anchored;
    vector<uint64_t> birth;

    explicit RuleVariables(size_t n) : anchored(n, 0), birth(n, 0) {}

    void add(const Atom &atom, const vector<int> &bit_of_predicate)
    {
        if (atom.is_negated() || atom.get_name() == "=")
            return;
        int bit = bit_of_predicate[atom.get_predicate_symbol_idx()];
        for (const Argument &arg : atom.get_arguments()) {
            if (arg.is_constant())
                continue;
            if (bit >= 0)
                birth[arg.get_index()] |= uint64_t(1) << bit;
            else
                anchored[arg.get_index()] = 1;
        }
    }
};
}  // namespace

GarbageAnalysis::GarbageAnalysis(const Task &task)
    : bit_of_predicate(task.predicates.size(), -1)
{
    const size_t num_predicates = task.predicates.size();
    // Birth predicates.
    vector<char> candidate(num_predicates, 0);
    for (size_t p = 0; p < num_predicates; ++p) {
        const Predicate &pred = task.predicates[p];
        candidate[p] = pred.getArity() == 1 && !pred.isStaticPredicate() &&
                       !pred.isDerivedPredicate() && pred.get_name() != "=";
    }
    for (const ActionSchema &schema : task.get_action_schemas()) {
        for (const Atom &eff : schema.get_effects()) {
            int p = eff.get_predicate_symbol_idx();
            if (!candidate[p])
                continue;
            if (eff.is_negated() || !eff.get_arguments()[0].is_fresh_var())
                candidate[p] = 0;
        }
    }
    for (size_t p = 0; p < num_predicates; ++p) {
        if (candidate[p]) {
            if (birth_predicates.size() == 64) {
                // Too many for the mask: analyse nothing, collect nothing.
                birth_predicates.clear();
                fill(bit_of_predicate.begin(), bit_of_predicate.end(), -1);
                return;
            }
            bit_of_predicate[p] = int(birth_predicates.size());
            birth_predicates.push_back(int(p));
        }
    }

    // Birth sets of the fresh variables.
    for (const ActionSchema &schema : task.get_action_schemas()) {
        for (const FreshVariable &var : schema.get_fresh_variables()) {
            uint64_t mask = 0;
            for (const Atom &eff : schema.get_effects()) {
                int bit = bit_of_predicate[eff.get_predicate_symbol_idx()];
                if (bit < 0 || eff.is_negated())
                    continue;
                const Argument &arg = eff.get_arguments()[0];
                if (arg.is_fresh_var() && arg.get_index() == var.get_index())
                    mask |= uint64_t(1) << bit;
            }
            if (find(birth_sets.begin(), birth_sets.end(), mask) == birth_sets.end())
                birth_sets.push_back(mask);
        }
    }

    // Unanchored rule variables.
    auto add_blockers = [&](const RuleVariables &vars) {
        for (size_t v = 0; v < vars.anchored.size(); ++v) {
            if (!vars.anchored[v] &&
                find(blockers.begin(), blockers.end(), vars.birth[v]) == blockers.end())
                blockers.push_back(vars.birth[v]);
        }
    };
    for (const ActionSchema &schema : task.get_action_schemas()) {
        RuleVariables vars(schema.get_parameters().size());
        for (const Atom &atom : schema.get_precondition())
            vars.add(atom, bit_of_predicate);
        for (const Atom &atom : schema.get_static_precondition())
            vars.add(atom, bit_of_predicate);
        add_blockers(vars);
    }
    for (const Axiom &axiom : task.get_axioms()) {
        RuleVariables vars(axiom.get_parameters().size());
        for (const Atom &atom : axiom.get_body())
            vars.add(atom, bit_of_predicate);
        // Equalities and negated atoms never anchor: nothing to add.
        add_blockers(vars);
    }

    for (uint64_t set : birth_sets) {
        bool collectable = true;
        for (uint64_t blocker : blockers) {
            if ((blocker & ~set) == 0) {
                collectable = false;
                break;
            }
        }
        if (collectable)
            collectable_masks.push_back(set);
    }
}

bool GarbageAnalysis::is_collectable(uint64_t birth_mask) const
{
    return find(collectable_masks.begin(), collectable_masks.end(), birth_mask) !=
           collectable_masks.end();
}

void GarbageAnalysis::dump(const Task &task) const
{
    auto names = [&](uint64_t mask) {
        string s = "{";
        for (size_t b = 0; b < birth_predicates.size(); ++b) {
            if (mask >> b & 1) {
                if (s.size() > 1)
                    s += ", ";
                s += task.predicates[birth_predicates[b]].get_name();
            }
        }
        return s + "}";
    };
    cout << "Garbage collection: " << birth_predicates.size() << " birth predicates, "
         << collectable_masks.size() << " of " << birth_sets.size()
         << " birth sets collectable" << endl;
    for (uint64_t set : birth_sets)
        cout << "Garbage collection: objects born with " << names(set) << ": "
             << (is_collectable(set) ? "collectable" : "not collectable") << endl;
}

}  // namespace symmetry
