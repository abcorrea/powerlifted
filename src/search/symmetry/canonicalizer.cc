#include "canonicalizer.h"

#include "garbage.h"

#include "../action.h"
#include "../action_schema.h"
#include "../options.h"
#include "../states/state.h"
#include "../successor_generators/successor_generator.h"
#include "../task.h"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <unordered_map>

using namespace std;

namespace symmetry {

namespace {
struct Statistics {
    long calls = 0;                // states passed to the canonicalizer
    long with_created = 0;         // ... that contain created objects
    long renamed = 0;              // ... whose renaming is not the identity
    long with_dead = 0;            // ... that contain dead objects
    long dead_objects = 0;         // total number of dropped dead objects
    long garbage_atoms = 0;        // birth atoms dropped with garbage objects
    long refinement_ties = 0;      // ... where colour refinement leaves ties
    long tied_objects = 0;         // objects in non-singleton cells (summed)
    long ir_nodes = 0;             // individualization steps
    long ir_leaves = 0;            // leaves explored
    long leaves_differ = 0;        // states where explored leaves disagree
    long budget_exhausted = 0;     // states where the leaf budget was hit
    long max_created = 0;
    double seconds = 0;
};
Statistics stats;

inline uint64_t mix(uint64_t x)
{
    // splitmix64 finalizer
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

const uint64_t CREATED_TAG = 0xabcdef0123456789ULL;
const uint64_t INDIVIDUALIZED_TAG = 0x5851f42d4c957f2dULL;
}  // namespace

bool canonical_enabled()
{
    static const bool enabled = Options::param_bool("sym-canonical", false) || gc_enabled();
    return enabled;
}

bool validation_enabled()
{
    static const bool enabled = Options::param_bool("sym-validate", canonical_enabled());
    return enabled;
}

Canonicalizer::Canonicalizer(int num_original_objects)
    : num_original(num_original_objects),
      use_refinement(Options::param_bool("sym-refine", true)),
      use_ir(Options::param_bool("sym-ir", true)),
      use_trace(Options::param_bool("sym-trace", false)),
      max_leaves(max(1, Options::param_int("sym-leaves", 1))),
      num_live(0),
      leaves(0),
      leaves_differ(false)
{
}

Canonicalizer::Canonicalizer(const Task &task) : Canonicalizer(int(task.objects.size()))
{
    if (gc_enabled()) {
        auto analysis = make_shared<GarbageAnalysis>(task);
        if (analysis->any_collectable())
            garbage = analysis;
    }
}

int Canonicalizer::count_classes(const vector<uint64_t> &col)
{
    scratch.clear();
    for (int o : live)
        scratch.push_back(col[o]);
    sort(scratch.begin(), scratch.end());
    return int(unique(scratch.begin(), scratch.end()) - scratch.begin());
}

/*
  Colour refinement (1-WL) on the created objects. The colour of an object is
  refined with the multiset of atoms it occurs in, where original objects are
  identified by their index (they are fixed anchors) and created objects by
  their current colour. All colours are hashes of renaming-invariant data, so
  they do not depend on the incoming indices of the created objects.
*/
int Canonicalizer::refine(vector<uint64_t> &col, int classes)
{
    const int n = num_original;
    while (classes < num_live) {
        for (int o : live)
            acc[o] = 0;
        for (const DynAtom &atom : atoms) {
            uint64_t h = mix(uint64_t(atom.predicate));
            for (int a : *atom.args) {
                uint64_t v = a < n ? uint64_t(a) : mix(col[a - n] + CREATED_TAG);
                h = mix(h * 31 + v);
            }
            uint64_t pos = 1;
            for (int a : *atom.args) {
                if (a >= n)
                    acc[a - n] += mix(h + pos * 0x2545f4914f6cdd1dULL);
                ++pos;
            }
        }
        for (int o : live)
            col[o] = mix(col[o] * 0x100000001b3ULL + acc[o]);
        int new_classes = count_classes(col);
        if (new_classes == classes)
            break;
        classes = new_classes;
    }
    return classes;
}

void Canonicalizer::order_by_colour(const vector<uint64_t> &col, vector<int> &order) const
{
    order = live;  // sorted by incoming index
    stable_sort(order.begin(), order.end(), [&](int a, int b) { return col[a] < col[b]; });
}

void Canonicalizer::leaf(const vector<uint64_t> &col)
{
    ++stats.ir_leaves;
    ++leaves;
    vector<int> order;
    order_by_colour(col, order);
    if (max_leaves == 1) {
        best_order = std::move(order);
        return;
    }
    // Several leaves are compared by the renamed atoms they produce.
    vector<int> ren(renaming.size(), -1);
    for (size_t r = 0; r < order.size(); ++r)
        ren[order[r]] = num_original + int(r);
    vector<vector<int>> form;
    form.reserve(atoms.size());
    for (const DynAtom &atom : atoms) {
        vector<int> t;
        t.reserve(atom.args->size() + 1);
        t.push_back(atom.predicate);
        for (int a : *atom.args)
            t.push_back(a < num_original ? a : ren[a - num_original]);
        form.push_back(std::move(t));
    }
    sort(form.begin(), form.end());
    if (leaves == 1) {
        best_form = std::move(form);
        best_order = std::move(order);
    }
    else if (form != best_form) {
        leaves_differ = true;
        if (form < best_form) {
            best_form = std::move(form);
            best_order = std::move(order);
        }
    }
}

/*
  Individualization-refinement: pick the first non-singleton cell (in colour
  order, which is renaming-invariant), give one of its members a unique
  colour and refine again, until all cells are singletons. The choice of the
  member is the only part that depends on the incoming indices. It is
  irrelevant if the members of the cell are in the same orbit; otherwise
  different choices may lead to different canonical forms, and we explore up
  to max_leaves of them and keep the smallest form.
*/
void Canonicalizer::search_ir(const vector<uint64_t> &col, int classes)
{
    if (classes == num_live) {
        leaf(col);
        return;
    }
    // First non-singleton cell in colour order; members in incoming order.
    vector<pair<uint64_t, int>> sorted;
    sorted.reserve(live.size());
    for (int o : live)
        sorted.emplace_back(col[o], o);
    sort(sorted.begin(), sorted.end());
    vector<int> cell;
    for (size_t i = 0; i + 1 < sorted.size(); ++i) {
        if (sorted[i].first == sorted[i + 1].first) {
            size_t j = i;
            while (j < sorted.size() && sorted[j].first == sorted[i].first)
                cell.push_back(sorted[j++].second);
            break;
        }
    }

    auto individualize = [&](int o, vector<uint64_t> &c) {
        ++stats.ir_nodes;
        c = col;
        c[o] = mix(c[o] + INDIVIDUALIZED_TAG);
        return refine(c, classes + 1);
    };

    if (use_trace) {
        // Only members whose individualization yields the smallest
        // refinement invariant can lead to the canonical form.
        vector<vector<uint64_t>> cols;
        vector<int> cls;
        uint64_t best_inv = 0;
        for (int o : cell) {
            vector<uint64_t> c;
            int k = individualize(o, c);
            uint64_t inv = uint64_t(k);
            for (int x : live)
                inv += mix(c[x]);
            if (cols.empty() || inv < best_inv) {
                cols.clear();
                cls.clear();
                best_inv = inv;
            }
            if (inv == best_inv) {
                cols.push_back(std::move(c));
                cls.push_back(k);
            }
        }
        for (size_t i = 0; i < cols.size(); ++i) {
            if (leaves >= max_leaves)
                break;
            search_ir(cols[i], cls[i]);
        }
    }
    else {
        for (int o : cell) {
            if (leaves >= max_leaves)
                break;
            vector<uint64_t> c;
            int k = individualize(o, c);
            search_ir(c, k);
        }
    }
}

bool Canonicalizer::compute(const DBState &state)
{
    ++stats.calls;
    const int n = num_original;
    const int k = state.get_number_objects() - n;
    if (k <= 0)
        return false;
    auto start = chrono::steady_clock::now();
    ++stats.with_created;
    stats.max_created = max(stats.max_created, long(k));

    atoms.clear();
    renaming.assign(k, -1);  // temporarily: -2 marks live objects
    if (garbage)
        birth_mask.assign(k, 0);
    for (const Relation &r : state.get_relations()) {
        const int bit = garbage ? garbage->birth_bit(r.predicate_symbol) : -1;
        if (bit >= 0) {
            // Birth atoms do not keep an object alive; they are added below
            // for the objects that are not garbage.
            for (const GroundAtom &t : r.tuples)
                if (t[0] >= n)
                    birth_mask[t[0] - n] |= uint64_t(1) << bit;
            continue;
        }
        for (const GroundAtom &t : r.tuples) {
            bool dynamic = false;
            for (int a : t) {
                if (a >= n) {
                    dynamic = true;
                    renaming[a - n] = -2;
                }
            }
            if (dynamic)
                atoms.push_back({r.predicate_symbol, &t});
        }
    }
    if (garbage) {
        // A dead object (only birth atoms) stays unless its birth set is
        // collectable; the birth atoms of all remaining objects count.
        for (int o = 0; o < k; ++o)
            if (renaming[o] != -2 && birth_mask[o] != 0 &&
                !garbage->is_collectable(birth_mask[o]))
                renaming[o] = -2;
        for (const Relation &r : state.get_relations()) {
            if (garbage->birth_bit(r.predicate_symbol) < 0)
                continue;
            for (const GroundAtom &t : r.tuples) {
                if (t[0] < n)
                    continue;
                if (renaming[t[0] - n] == -2)
                    atoms.push_back({r.predicate_symbol, &t});
                else
                    ++stats.garbage_atoms;
            }
        }
    }
    live.clear();
    for (int o = 0; o < k; ++o)
        if (renaming[o] == -2)
            live.push_back(o);
    num_live = int(live.size());
    if (num_live < k) {
        ++stats.with_dead;
        stats.dead_objects += k - num_live;
    }

    best_order = live;
    if (use_refinement && num_live > 1) {
        colour.assign(k, 0);
        acc.assign(k, 0);
        int classes = refine(colour, 1);
        if (classes < num_live) {
            ++stats.refinement_ties;
            stats.tied_objects += num_live - classes;
        }
        if (classes < num_live && use_ir) {
            leaves = 0;
            leaves_differ = false;
            search_ir(colour, classes);
            if (leaves_differ)
                ++stats.leaves_differ;
            if (leaves >= max_leaves && max_leaves > 1)
                ++stats.budget_exhausted;
        }
        else {
            order_by_colour(colour, best_order);
        }
    }

    bool identity = (num_live == k);
    for (int r = 0; r < num_live; ++r) {
        renaming[best_order[r]] = n + r;
        if (best_order[r] != r)
            identity = false;
    }
    if (!identity)
        ++stats.renamed;
    stats.seconds += chrono::duration<double>(chrono::steady_clock::now() - start).count();
    return !identity;
}

DBState Canonicalizer::apply(const DBState &state) const
{
    vector<Relation> relations;
    relations.reserve(state.get_relations().size());
    for (const Relation &r : state.get_relations()) {
        unordered_set<GroundAtom, TupleHash> tuples;
        tuples.reserve(r.tuples.size());
        for (const GroundAtom &t : r.tuples) {
            GroundAtom renamed(t);
            bool dropped = false;
            for (size_t i = 0; i < renamed.size(); ++i) {
                renamed[i] = rename(renamed[i]);
                dropped = dropped || renamed[i] < 0;
            }
            if (!dropped)  // atoms of garbage objects disappear
                tuples.insert(std::move(renamed));
        }
        relations.emplace_back(r.predicate_symbol, std::move(tuples));
    }
    return DBState(std::move(relations), vector<bool>(state.get_nullary_atoms()),
                   get_new_number_objects());
}

vector<LiftedOperatorId> decanonicalize_plan(const vector<LiftedOperatorId> &plan,
                                             const Task &task,
                                             SuccessorGenerator &generator)
{
    Canonicalizer canonicalizer(task);
    vector<LiftedOperatorId> real_plan;
    DBState canonical = task.initial_state;
    if (canonicalizer.compute(canonical))
        canonical = canonicalizer.apply(canonical);
    DBState real = task.initial_state;
    // Maps an object index of the canonical state to the index of the same
    // object in the real state.
    vector<int> to_real(canonical.get_number_objects());
    for (size_t i = 0; i < to_real.size(); ++i)
        to_real[i] = int(i);

    for (const LiftedOperatorId &op : plan) {
        const ActionSchema &action = task.get_action_schema_by_index(op.get_index());
        vector<int> instantiation;
        for (int obj : op.get_instantiation())
            instantiation.push_back(to_real.at(obj));
        unordered_map<int, int> fresh;
        int next = real.get_number_objects();
        // The successor of the canonical state before renaming: old objects
        // keep their indices and the created ones are appended.
        const auto canonical_fresh = op.get_fresh_vars_mapping();
        vector<int> pre_to_real(to_real);
        pre_to_real.resize(canonical.get_number_objects() + action.get_fresh_variables().size(),
                           -1);
        for (const FreshVariable &var : action.get_fresh_variables()) {
            fresh[var.get_index()] = next;
            pre_to_real.at(canonical_fresh.at(var.get_index())) = next;
            ++next;
        }
        LiftedOperatorId real_op(op.get_index(), std::move(instantiation), fresh);

        DBState successor = generator.generate_successor(op, action, canonical);
        if (canonicalizer.compute(successor)) {
            to_real.assign(canonicalizer.get_new_number_objects(), -1);
            for (size_t obj = 0; obj < pre_to_real.size(); ++obj) {
                int renamed = canonicalizer.rename(int(obj));
                if (renamed >= 0)
                    to_real[renamed] = pre_to_real[obj];
            }
            canonical = canonicalizer.apply(successor);
        }
        else {
            to_real = std::move(pre_to_real);
            canonical = std::move(successor);
        }
        real = generator.generate_successor(real_op, action, real);
        real_plan.push_back(std::move(real_op));
    }
    return real_plan;
}

bool validate_plan(const vector<LiftedOperatorId> &plan,
                   const Task &task,
                   SuccessorGenerator &generator)
{
    DBState state = task.initial_state;
    int step = 0;
    for (const LiftedOperatorId &op : plan) {
        ++step;
        const ActionSchema &action = task.get_action_schema_by_index(op.get_index());
        bool applicable = false;
        for (const LiftedOperatorId &candidate : generator.get_applicable_actions(action, state)) {
            if (candidate.get_instantiation() == op.get_instantiation() &&
                candidate.get_fresh_vars_mapping() == op.get_fresh_vars_mapping()) {
                applicable = true;
                break;
            }
        }
        if (!applicable) {
            cerr << "Plan validation failed: step " << step << " (" << action.get_name()
                 << ") is not applicable." << endl;
            return false;
        }
        state = generator.generate_successor(op, action, state);
    }
    if (!task.is_goal(state)) {
        cerr << "Plan validation failed: the final state is not a goal state." << endl;
        return false;
    }
    return true;
}

void print_statistics()
{
    if (!canonical_enabled())
        return;
    cout << "Symmetry: canonicalized states: " << stats.calls << endl;
    cout << "Symmetry: states with created objects: " << stats.with_created << endl;
    cout << "Symmetry: states renamed: " << stats.renamed << endl;
    cout << "Symmetry: states with dead objects: " << stats.with_dead << endl;
    cout << "Symmetry: dead objects dropped: " << stats.dead_objects << endl;
    if (gc_enabled())
        cout << "Symmetry: birth atoms of garbage objects dropped: " << stats.garbage_atoms
             << endl;
    cout << "Symmetry: states with ties after refinement: " << stats.refinement_ties << endl;
    cout << "Symmetry: tied objects after refinement: " << stats.tied_objects << endl;
    cout << "Symmetry: individualizations: " << stats.ir_nodes << endl;
    cout << "Symmetry: leaves explored: " << stats.ir_leaves << endl;
    cout << "Symmetry: states with differing leaves: " << stats.leaves_differ << endl;
    cout << "Symmetry: states with exhausted leaf budget: " << stats.budget_exhausted << endl;
    cout << "Symmetry: max created objects in a state: " << stats.max_created << endl;
    cout << "Symmetry: canonicalization time: " << stats.seconds << "s" << endl;
}

}  // namespace symmetry
