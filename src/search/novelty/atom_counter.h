#ifndef SEARCH_NOVELTY_ATOM_COUNTER_H_
#define SEARCH_NOVELTY_ATOM_COUNTER_H_

#include "../structures.h"

#include "../datalog/skolem.h"
#include "../states/state.h"
#include "../task.h"

#include "../options.h"

#include <algorithm>
#include <unordered_set>
#include <utility>
#include <vector>

/*
 * This class simply stores a set of atoms and, given a state, checks how many of these atoms
 * are true in the given state.
 *
 * More info: some local profiling showed that the atom counter (for BFWS with R[X]) accounts for
 * less than 3% of the total time.
 *
 * Object creation: the useful atoms of a relaxed plan refer to objects that
 * the plan creates through Skolem constants (datalog/skolem.h), which never
 * occur in a state. Such atoms are kept apart as *patterns*: a pattern is
 * achieved in a state if some tuple of the state instantiates it, where a
 * Skolem position stands for any created object and equal Skolem constants
 * must be instantiated by the same object. With --param p1-rx-joint=1 the
 * patterns of one Skolem constant must additionally be witnessed by a single
 * created object (the count of the best witness is used), e.g. "p in t" and
 * "t at l" for the same relaxed truck t. Tasks without object creation have
 * no patterns and are counted exactly as before.
 *
 */
class AtomCounter {

    std::vector<std::vector<GroundAtom>> atoms;
    std::unordered_set<int> positive_nullary;
    std::unordered_set<int> negative_nullary;

    // Atoms with Skolem constants, per predicate.
    std::vector<std::vector<GroundAtom>> patterns;
    size_t number_patterns = 0;
    bool joint_witness = false;
    // Scratch data.
    mutable std::vector<char> pattern_achieved;
    mutable std::vector<std::pair<long long, int>> witnessed; // ((skolem, object), pattern)

    static bool has_skolem(const GroundAtom &atom) {
        for (int o : atom)
            if (datalog::Skolem::is_skolem(o)) return true;
        return false;
    }

    // Skolem::matches plus: equal Skolem constants -> equal objects.
    static bool instantiates(const GroundAtom &pattern, const GroundAtom &tuple, int n) {
        if (!datalog::Skolem::matches(pattern, tuple, n)) return false;
        for (size_t i = 0; i < pattern.size(); ++i) {
            if (!datalog::Skolem::is_skolem(pattern[i])) continue;
            for (size_t j = i + 1; j < pattern.size(); ++j)
                if (pattern[j] == pattern[i] && tuple[j] != tuple[i]) return false;
        }
        return true;
    }

    int count_unachieved_patterns(const DBState &state, const Task &task) const {
        const int n = task.initial_state.get_number_objects();
        int achieved = 0;
        int id_offset = 0;
        witnessed.clear();
        for (size_t i = 0; i < patterns.size(); ++i) {
            const auto &pats = patterns[i];
            if (pats.empty()) continue;
            pattern_achieved.assign(pats.size(), 0);
            size_t open = pats.size();
            for (const GroundAtom &tuple : state.get_tuples_of_relation(i)) {
                bool created = false;
                for (int o : tuple) created = created || (o >= n);
                if (!created) continue;
                for (size_t j = 0; j < pats.size(); ++j) {
                    if (!joint_witness && pattern_achieved[j]) continue;
                    if (!instantiates(pats[j], tuple, n)) continue;
                    if (joint_witness) {
                        for (size_t k = 0; k < tuple.size(); ++k) {
                            if (datalog::Skolem::is_skolem(pats[j][k])) {
                                // The first Skolem constant owns the pattern.
                                witnessed.emplace_back(
                                    (static_cast<long long>(pats[j][k]) << 32) | unsigned(tuple[k]),
                                    id_offset + int(j));
                                break;
                            }
                        }
                    }
                    else {
                        pattern_achieved[j] = 1;
                        ++achieved;
                        --open;
                    }
                }
                if (!joint_witness && open == 0) break;
            }
            id_offset += int(pats.size());
        }
        if (joint_witness && !witnessed.empty()) {
            // For every Skolem constant: the largest number of its patterns
            // instantiated by one object.
            std::sort(witnessed.begin(), witnessed.end());
            witnessed.erase(std::unique(witnessed.begin(), witnessed.end()), witnessed.end());
            size_t i = 0;
            while (i < witnessed.size()) {
                const int skolem = int(witnessed[i].first >> 32);
                int best = 0;
                while (i < witnessed.size() && int(witnessed[i].first >> 32) == skolem) {
                    size_t j = i;
                    while (j < witnessed.size() && witnessed[j].first == witnessed[i].first) ++j;
                    best = std::max(best, int(j - i));
                    i = j;
                }
                achieved += best;
            }
        }
        return int(number_patterns) - achieved;
    }

public:
    AtomCounter() = default;

    AtomCounter(const std::vector<std::vector<GroundAtom>> &atoms_,
                const std::unordered_set<int> &positive,
                const std::unordered_set<int> &negative) :
        atoms(atoms_), positive_nullary(positive), negative_nullary(negative) {
        if (!datalog::Skolem::active()) return;
        joint_witness = Options::param_bool("p1-rx-joint", false);
        patterns.resize(atoms.size());
        for (size_t i = 0; i < atoms.size(); ++i) {
            std::vector<GroundAtom> exact;
            for (const GroundAtom &atom : atoms[i]) {
                if (has_skolem(atom)) {
                    patterns[i].push_back(atom);
                    ++number_patterns;
                }
                else {
                    exact.push_back(atom);
                }
            }
            atoms[i].swap(exact);
        }
    }

    size_t get_number_of_patterns() const { return number_patterns; }

    int compute_unreached_nullary_atoms(const std::vector<bool> &nullary_atoms) const {
        int h = 0;
        for (int pred : positive_nullary) {
            if (!nullary_atoms[pred]) {
                h++;
            }
        }
        for (int pred : negative_nullary) {
            if (nullary_atoms[pred]) {
                h++;
            }
        }
        return h;
    }

    int count_unachieved_atoms(const DBState &state, const Task &task) const {
        int count = 0;

        count += compute_unreached_nullary_atoms(state.get_nullary_atoms());

        for (size_t i = 0; i < atoms.size(); ++i) {
            for (const auto &tuple : atoms[i]) {
                if (state.get_tuples_of_relation(i).count(tuple) == 0)
                    ++count;
            }
        }
        if (number_patterns > 0)
            count += count_unachieved_patterns(state, task);
        return count;
    }

    size_t get_total_number_of_atoms() {
        size_t s = positive_nullary.size() + negative_nullary.size();
        for (const auto &v : atoms) {
            s += v.size();
        }
        s += number_patterns;
        return s;
    }
};

#endif //SEARCH_NOVELTY_ATOM_COUNTER_H_
