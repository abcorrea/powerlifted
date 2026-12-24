#ifndef SEARCH_NOVELTY_OBJECT_CREATION_NOVELTY_H_
#define SEARCH_NOVELTY_OBJECT_CREATION_NOVELTY_H_

#include "../action_schema.h"
#include "../states/state.h"
#include "../structures.h"
#include "../task.h"

#include "../parallel_hashmap/phmap.h"
#include "../utils/hash.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

/*
 * Novelty measures that understand created objects.
 *
 * Created objects are named by their index, which is the creation order along
 * the path that first reached the state. Such names are meaningless for
 * novelty: "at(obj#7, l3)" is a different atom for every interleaving of the
 * creation actions. The evaluator below maps every state to a set of integer
 * *features* and computes novelty (width 1 or 2) over features, where a
 * feature is an atom in which every created object was replaced by an
 * abstract name. The abstraction is chosen with "--param nov-oc=VARIANT":
 *
 *   skip   atoms mentioning a created object give no feature at all;
 *   plain  created objects keep their index (global creation rank);
 *   class  placeholder abstraction: a created object is replaced by the
 *          placeholder of its class, at(obj#7, l3) -> at(NEW-truck, l3);
 *   rank   a created object is replaced by (class, rank), where rank is its
 *          position in creation order among the created objects of its class;
 *   sig    a created object is replaced by its "signature": its class plus
 *          the multiset of atoms it occurs in (other created objects are
 *          replaced by their class placeholder). in(p1, obj#7) becomes
 *          in(p1, <truck with at(_, l3)>). Always uses the full state check.
 *          With nov-oc-sig-atoms=single (default all) only atoms with exactly
 *          one created object contribute to signatures.
 *
 * Orthogonal knobs:
 *   nov-oc-class=type|schema|none   (default type) what the class of a
 *          created object is: the set of type predicates that hold for it
 *          in the state, the pair (creating schema, fresh variable), or a
 *          single class for all created objects. "schema" relies on object
 *          indices being creation ranks, so it must not be combined with a
 *          renaming of created objects (sym-canonical);
 *   nov-oc-count=N   (default 1) counting abstraction: the features of an
 *          abstract atom A are (A, k) for 1 <= k <= min(N, number of concrete
 *          atoms of the state abstracted to A), so "a second truck at l3" is
 *          novel once when N >= 2;
 *   nov-oc-part=none|created|classes   (default none) extra novelty partition
 *          feature next to (#unsatisfied goals, #relevant atoms): the number
 *          of created objects, in total or per class, each capped at
 *          nov-oc-part-cap (default 3).
 *
 * In BFWS, "--param nov-oc-tiebreak=VARIANT" adds a second evaluator (of
 * width nov-oc-tiebreak-width, default 1) whose novelty breaks ties between
 * states of equal primary novelty, before the number of unsatisfied goals.
 *
 * The classes of the created objects of a state are not stored in the state.
 * They are tracked by the search engine as a "creation sequence" id (see
 * CreatedObjectClasses), an index into a trie of class sequences.
 *
 * The interface mirrors StandardNovelty (number of unsatisfied goals and
 * relevant atoms select the partition; an optional list of added atoms
 * selects the cheaper effects-only check), so that the R_x / alternated /
 * dual-queue BFWS variants can use the same abstraction.
 */

class CreatedObjectClasses {
    // class of the j-th fresh variable of every action schema
    std::vector<std::vector<int>> class_of_fresh_variable;
    int number_classes = 1;

    // Trie over class sequences. Node 0 is the empty sequence.
    std::vector<std::pair<int, int>> nodes;  // (parent, class)
    phmap::flat_hash_map<std::uint64_t, int> children;

    // Mode "type": classes are read off the type atoms of the state, which
    // also works when created objects are renamed (symmetry reduction).
    bool from_state = false;
    int original_number_objects = 0;
    std::vector<int> type_predicates;
    std::vector<std::uint64_t> type_mask;
    phmap::flat_hash_map<std::uint64_t, int> class_of_type_mask;

    int child(int parent, int cls);

public:
    CreatedObjectClasses() = default;
    CreatedObjectClasses(const Task &task, const std::string &mode);

    int root() const { return 0; }

    //! Sequence of a successor reached by applying the given schema.
    int extend(int sequence, const ActionSchema &action);

    //! Classes of all created objects of the state, by object index.
    void get_classes(const DBState &state, int sequence, std::vector<int> &classes);

    int get_number_classes() const { return number_classes; }
};

class ObjectCreationNovelty {
public:
    static const int GOAL_STATE = 0;
    static const int NOVELTY_GREATER_THAN_TWO = 3;

    //! True if "--param nov-oc=..." was given.
    static bool is_enabled();

    //! The variant is taken from "--param nov-oc" unless a name is given.
    //! A second evaluator that is given the creation sequences of another
    //! one (tie-breaking) must share its class tracker.
    ObjectCreationNovelty(const Task &task, int width, const std::string &variant_name = "",
                          const ObjectCreationNovelty *share_classes_with = nullptr);

    int root_sequence() const { return classes.root(); }
    int child_sequence(int parent_sequence, const ActionSchema &action)
    {
        return classes.extend(parent_sequence, action);
    }

    /*
     * Novelty of the state (1, 2, or NOVELTY_GREATER_THAN_TWO; GOAL_STATE if
     * there is no unsatisfied goal). If added_atoms is not null, only feature
     * tuples containing a feature of an added atom are checked. This is
     * equivalent to the full check if the parent state was evaluated in the
     * same partition.
     */
    int compute_novelty(const DBState &state,
                        int sequence,
                        int number_unsatisfied_goals,
                        int number_unsatisfied_relevant_atoms,
                        const std::vector<std::pair<int, GroundAtom>> *added_atoms = nullptr);

    void print_statistics() const;

private:
    enum class Variant { SKIP, PLAIN, CLASS, RANK, SIG };
    enum class Partition { NONE, CREATED, CLASSES };

    using AtomMap = phmap::flat_hash_map<GroundAtom, int, utils::Hash<GroundAtom>>;

    struct Layer {
        phmap::flat_hash_set<int> k1;
        phmap::flat_hash_set<std::uint64_t> k2;
    };

    Variant variant;
    Partition partition;
    int width;
    int count_cap;
    int partition_cap;
    int original_number_objects;
    bool signature_single_only;

    std::shared_ptr<CreatedObjectClasses> classes_ptr;
    CreatedObjectClasses &classes;

    // Feature interning. Abstract atoms get ids through atom_ids (one map per
    // predicate); (abstract atom, k >= 2) pairs through count_ids.
    std::vector<AtomMap> atom_ids;
    phmap::flat_hash_map<std::uint64_t, int> count_ids;
    phmap::flat_hash_map<std::uint64_t, int> signature_ids;
    int number_features = 0;

    phmap::flat_hash_map<std::vector<int>, Layer, utils::Hash<std::vector<int>>> layers;

    // Scratch data, reused between calls.
    std::vector<int> object_classes;
    std::vector<int> object_code;        // code of created object i
    std::vector<std::uint64_t> object_signature;
    std::vector<int> features;           // features of the current state
    std::vector<char> feature_is_delta;  // parallel to features
    std::vector<int> base_features;      // distinct abstract atom ids
    std::vector<int> base_count;         // indexed by abstract atom id
    std::vector<char> base_is_delta;     // indexed by abstract atom id
    std::vector<int> partition_key;

    bool is_created(int object) const { return object >= original_number_objects; }

    int intern_atom(int predicate, const GroundAtom &atom);
    int intern_count(int base, int k);

    void compute_object_codes(const DBState &state, int sequence);
    // Returns false if the atom gives no feature (variant skip).
    bool abstract_atom(const GroundAtom &atom, GroundAtom &result) const;
    void compute_features(const DBState &state,
                          const std::vector<std::pair<int, GroundAtom>> *added_atoms);
    Layer &get_layer(const DBState &state, int unsatisfied_goals, int unsatisfied_relevant);
};

#endif  // SEARCH_NOVELTY_OBJECT_CREATION_NOVELTY_H_
