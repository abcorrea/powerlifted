#include "object_creation_novelty.h"

#include "../options.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>

using namespace std;

namespace {
uint64_t mix(uint64_t x)
{
    // splitmix64 finalizer
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

uint64_t pair_key(int a, int b)
{
    return (static_cast<uint64_t>(static_cast<uint32_t>(a)) << 32) |
           static_cast<uint32_t>(b);
}
}  // namespace

CreatedObjectClasses::CreatedObjectClasses(const Task &task, const string &mode)
{
    if (mode != "type" && mode != "schema" && mode != "none") {
        cerr << "Unknown value for --param nov-oc-class: " << mode
             << " (expected type, schema or none)" << endl;
        exit(-1);
    }
    nodes.emplace_back(-1, -1);
    original_number_objects = task.initial_state.get_number_objects();
    if (mode == "type") {
        from_state = true;
        for (size_t i = 0; i < task.predicates.size(); ++i) {
            if (task.predicates[i].get_name().rfind("type@", 0) == 0 &&
                task.predicates[i].getArity() == 1)
                type_predicates.push_back(i);
        }
    }
    int next_class = 0;
    for (const ActionSchema &action : task.get_action_schemas()) {
        vector<int> action_classes;
        for (size_t j = 0; j < action.get_fresh_variables().size(); ++j)
            action_classes.push_back(mode == "schema" ? next_class++ : 0);
        class_of_fresh_variable.push_back(std::move(action_classes));
    }
    number_classes = max(1, next_class);
}

int CreatedObjectClasses::child(int parent, int cls)
{
    auto it = children.insert({pair_key(parent, cls), static_cast<int>(nodes.size())});
    if (it.second)
        nodes.emplace_back(parent, cls);
    return it.first->second;
}

int CreatedObjectClasses::extend(int sequence, const ActionSchema &action)
{
    if (from_state)
        return 0;
    for (int cls : class_of_fresh_variable[action.get_index()])
        sequence = child(sequence, cls);
    return sequence;
}

void CreatedObjectClasses::get_classes(const DBState &state, int sequence, vector<int> &result)
{
    result.clear();
    if (from_state) {
        size_t created = max(0, state.get_number_objects() - original_number_objects);
        type_mask.assign(created, 0);
        for (size_t t = 0; t < type_predicates.size(); ++t) {
            for (const GroundAtom &tuple : state.get_tuples_of_relation(type_predicates[t])) {
                size_t idx = tuple[0] - original_number_objects;
                if (tuple[0] >= original_number_objects && idx < created)
                    type_mask[idx] |= uint64_t(1) << (t % 64);
            }
        }
        result.resize(created);
        for (size_t i = 0; i < created; ++i) {
            auto it = class_of_type_mask.insert({type_mask[i], int(class_of_type_mask.size())});
            result[i] = it.first->second;
        }
        number_classes = max<int>(1, class_of_type_mask.size());
        return;
    }
    while (sequence != 0) {
        result.push_back(nodes[sequence].second);
        sequence = nodes[sequence].first;
    }
    reverse(result.begin(), result.end());
}

bool ObjectCreationNovelty::is_enabled() { return Options::has_param("nov-oc"); }

ObjectCreationNovelty::ObjectCreationNovelty(const Task &task, int width,
                                             const string &variant_name,
                                             const ObjectCreationNovelty *share_classes_with)
    : width(width),
      count_cap(max(1, Options::param_int("nov-oc-count", 1))),
      partition_cap(max(0, Options::param_int("nov-oc-part-cap", 3))),
      original_number_objects(task.initial_state.get_number_objects()),
      signature_single_only(Options::param("nov-oc-sig-atoms", "all") == "single"),
      classes_ptr(share_classes_with
                      ? share_classes_with->classes_ptr
                      : make_shared<CreatedObjectClasses>(
                            task, Options::param("nov-oc-class", "type"))),
      classes(*classes_ptr),
      atom_ids(task.initial_state.get_relations().size())
{
    const string v = variant_name.empty() ? Options::param("nov-oc", "class") : variant_name;
    if (v == "skip")
        variant = Variant::SKIP;
    else if (v == "plain")
        variant = Variant::PLAIN;
    else if (v == "class")
        variant = Variant::CLASS;
    else if (v == "rank")
        variant = Variant::RANK;
    else if (v == "sig")
        variant = Variant::SIG;
    else {
        cerr << "Unknown value for --param nov-oc: " << v
             << " (expected skip, plain, class, rank or sig)" << endl;
        exit(-1);
    }
    const string p = Options::param("nov-oc-part", "none");
    if (p == "none")
        partition = Partition::NONE;
    else if (p == "created")
        partition = Partition::CREATED;
    else if (p == "classes")
        partition = Partition::CLASSES;
    else {
        cerr << "Unknown value for --param nov-oc-part: " << p
             << " (expected none, created or classes)" << endl;
        exit(-1);
    }
    cout << "Object-creation novelty: variant=" << v
         << " class=" << Options::param("nov-oc-class", "type")
         << " count=" << count_cap << " partition=" << p
         << " partition-cap=" << partition_cap << endl;
}

int ObjectCreationNovelty::intern_atom(int predicate, const GroundAtom &atom)
{
    auto it = atom_ids[predicate].insert({atom, number_features});
    if (it.second) {
        ++number_features;
        base_count.push_back(0);
        base_is_delta.push_back(0);
    }
    return it.first->second;
}

int ObjectCreationNovelty::intern_count(int base, int k)
{
    auto it = count_ids.insert({pair_key(base, k), number_features});
    if (it.second) {
        ++number_features;
        base_count.push_back(0);
        base_is_delta.push_back(0);
    }
    return it.first->second;
}

void ObjectCreationNovelty::compute_object_codes(const DBState &state, int sequence)
{
    classes.get_classes(state, sequence, object_classes);
    // A tracked sequence can disagree with the state if the state was
    // renamed (symmetry reduction); be defensive.
    size_t created = max(0, state.get_number_objects() - original_number_objects);
    object_classes.resize(created, 0);
    object_code.assign(created, 0);

    // Upper bound on the number of classes, so that codes stay stable when
    // classes are discovered during the search.
    const int nclasses = 1024;
    if (variant == Variant::CLASS) {
        for (size_t i = 0; i < created; ++i)
            object_code[i] = -(1 + object_classes[i]);
    }
    else if (variant == Variant::RANK) {
        vector<int> next_rank(classes.get_number_classes(), 0);
        for (size_t i = 0; i < created; ++i) {
            int cls = object_classes[i];
            object_code[i] = -(1 + cls + nclasses * next_rank[cls]++);
        }
    }
    else if (variant == Variant::SIG) {
        object_signature.assign(created, 0);
        for (const Relation &relation : state.get_relations()) {
            for (const GroundAtom &tuple : relation.tuples) {
                int number_created = 0;
                for (int e : tuple)
                    if (is_created(e))
                        ++number_created;
                if (number_created == 0 || (signature_single_only && number_created > 1))
                    continue;
                // Hash of the atom with created objects replaced by their class.
                uint64_t h = mix(relation.predicate_symbol + 1);
                for (int e : tuple) {
                    int code = is_created(e) ? -(1 + object_classes[e - original_number_objects]) : e;
                    h = mix(h ^ static_cast<uint64_t>(static_cast<uint32_t>(code)));
                }
                for (size_t pos = 0; pos < tuple.size(); ++pos) {
                    int e = tuple[pos];
                    if (is_created(e))
                        object_signature[e - original_number_objects] += mix(h + pos + 1);
                }
            }
        }
        for (size_t i = 0; i < created; ++i) {
            uint64_t key = mix(object_signature[i] ^ mix(object_classes[i] + 1));
            auto it = signature_ids.insert({key, static_cast<int>(signature_ids.size())});
            object_code[i] = -(1 + it.first->second);
        }
    }
}

bool ObjectCreationNovelty::abstract_atom(const GroundAtom &atom, GroundAtom &result) const
{
    result = atom;
    if (variant == Variant::PLAIN)
        return true;
    for (size_t i = 0; i < result.size(); ++i) {
        int e = result[i];
        if (!is_created(e))
            continue;
        if (variant == Variant::SKIP)
            return false;
        size_t idx = e - original_number_objects;
        // Objects unknown to the state (cannot happen for well-formed input).
        result[i] = idx < object_code.size() ? object_code[idx] : -1;
    }
    return true;
}

void ObjectCreationNovelty::compute_features(const DBState &state,
                                             const vector<pair<int, GroundAtom>> *added_atoms)
{
    for (int base : base_features) {
        base_count[base] = 0;
        base_is_delta[base] = 0;
    }
    base_features.clear();
    features.clear();
    feature_is_delta.clear();

    GroundAtom abstract;
    for (const Relation &relation : state.get_relations()) {
        for (const GroundAtom &tuple : relation.tuples) {
            if (!abstract_atom(tuple, abstract))
                continue;
            int base = intern_atom(relation.predicate_symbol, abstract);
            if (base_count[base]++ == 0)
                base_features.push_back(base);
        }
    }
    const vector<bool> &nullary = state.get_nullary_atoms();
    for (size_t i = 0; i < nullary.size(); ++i) {
        if (!nullary[i])
            continue;
        int base = intern_atom(i, GroundAtom());
        if (base_count[base]++ == 0)
            base_features.push_back(base);
    }

    if (added_atoms) {
        for (const auto &added : *added_atoms) {
            if (!abstract_atom(added.second, abstract))
                continue;
            auto it = atom_ids[added.first].find(abstract);
            // Atoms that are added and are not in the state do not happen,
            // but an added atom can be skipped or deleted by a later effect.
            if (it != atom_ids[added.first].end())
                base_is_delta[it->second] = 1;
        }
    }

    // intern_count may grow base_count/base_is_delta but never base_features.
    for (int base : base_features) {
        char delta = added_atoms ? base_is_delta[base] : 1;
        features.push_back(base);
        feature_is_delta.push_back(delta);
        int levels = min(count_cap, base_count[base]);
        for (int k = 2; k <= levels; ++k) {
            features.push_back(intern_count(base, k));
            feature_is_delta.push_back(delta);
        }
    }
}

ObjectCreationNovelty::Layer &ObjectCreationNovelty::get_layer(const DBState &state,
                                                               int unsatisfied_goals,
                                                               int unsatisfied_relevant)
{
    partition_key.clear();
    partition_key.push_back(unsatisfied_goals);
    partition_key.push_back(unsatisfied_relevant);
    if (partition == Partition::CREATED) {
        partition_key.push_back(
            min(partition_cap, state.get_number_objects() - original_number_objects));
    }
    else if (partition == Partition::CLASSES) {
        size_t start = partition_key.size();
        partition_key.resize(start + classes.get_number_classes(), 0);
        for (int cls : object_classes) {
            int &c = partition_key[start + cls];
            c = min(partition_cap, c + 1);
        }
        // Classes are discovered during the search: keep the key canonical.
        while (partition_key.size() > start && partition_key.back() == 0)
            partition_key.pop_back();
    }
    return layers[partition_key];
}

int ObjectCreationNovelty::compute_novelty(const DBState &state,
                                           int sequence,
                                           int number_unsatisfied_goals,
                                           int number_unsatisfied_relevant_atoms,
                                           const vector<pair<int, GroundAtom>> *added_atoms)
{
    if (number_unsatisfied_goals == 0)
        return GOAL_STATE;

    // Signatures of objects change when atoms are deleted, so the features of
    // untouched atoms can change: the effects-only check is not applicable.
    if (variant == Variant::SIG)
        added_atoms = nullptr;

    compute_object_codes(state, sequence);
    compute_features(state, added_atoms);
    Layer &layer = get_layer(state, number_unsatisfied_goals, number_unsatisfied_relevant_atoms);

    int novelty = NOVELTY_GREATER_THAN_TWO;
    const size_t n = features.size();
    for (size_t i = 0; i < n; ++i) {
        if (feature_is_delta[i] && layer.k1.insert(features[i]).second)
            novelty = 1;
    }
    if (width == 1)
        return novelty;

    bool found_pair = false;
    for (size_t i = 0; i < n; ++i) {
        if (!feature_is_delta[i])
            continue;
        int f1 = features[i];
        for (size_t j = 0; j < n; ++j) {
            // Pairs of two delta features are visited from the smaller index.
            if (j == i || (feature_is_delta[j] && j < i))
                continue;
            int f2 = features[j];
            if (layer.k2.insert(pair_key(min(f1, f2), max(f1, f2))).second)
                found_pair = true;
        }
    }
    if (found_pair)
        novelty = min(novelty, 2);
    return novelty;
}

void ObjectCreationNovelty::print_statistics() const
{
    cout << "Object-creation novelty features: " << number_features << endl;
    cout << "Object-creation novelty partitions: " << layers.size() << endl;
}
