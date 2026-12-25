# Object creation, the delete relaxation and the chase

Design notes. Nothing here was benchmarked (the machine was busy); every performance
statement is a prediction from reading the code and the domains. Sources are marked:
**[P25]** = Corrêa, *Delete-Free Planning with Object Creation is Undecidable*, ICAPS 2025
(`abcorrea.github.io/assets/pdf/correa-icaps2025.pdf`, read in full);
**[P24]** = Corrêa, De Giacomo, Helmert, Rubin, *Planning with Object Creation*, ICAPS 2024;
**[lit]** = chase literature recalled from memory, not re-fetched (Fagin et al. 2005; Marnette 2009;
Krötzsch & Rudolph 2011; Cuenca Grau et al. 2013; Baget et al. 2011; Calì, Gottlob, Kifer 2013);
**[own]** = my analysis of this code base and the benchmark domains.

## 1. What the paper proves [P25]

The paper has no numbered sections; statements are cited by number and section title.

**Setting ("Delete-Free Planning with Object Creation").** A task is `Π+ = <L, A, I, G>`, positive
STRIPS: a schema is `a = <pre(a), add(a)>` with `vars(a) = <params(a), fresh(a)>`,
`vars(pre(a)) ⊆ params(a)`, `vars(add(a)) ⊆ params(a) ∪ fresh(a)`. An assignment maps parameters
to objects of the state and fresh variables to objects *not* in the state; the successor adds the
new objects to the universe and the instantiated add atoms to the relations. The goal is a set of
ground atoms and "only mentions constants". No negation, no deletes, no (in)equality.

**Chase ("Datalog± and the Chase Procedure").** Rules `∃Y q(T,Y) ← p1(T1),…,pn(Tn)` with a
single head atom; rules with `Y ≠ ∅` are tgds. The paper restricts itself to the **oblivious
chase**: a rule is applicable whenever a body homomorphism `h` exists, every existential variable
gets a fresh labelled null, and (footnote 2) the same pair `<r, h>` is never applied twice.
`chase(F,R)` is the union of the possibly infinite sequence.
*Definition 2 (AtomInChase)*: is a constant-only atom in `chase(F,R)`?
*Theorem 1*: AtomInChase is undecidable (Beeri & Vardi 1984; Calì, Gottlob, Kifer 2013).

**Results ("Undecidability of Delete-Free Planning with Object Creation").**
- *Lemma 2*: if a relaxed plan contains two *redundant* ground actions (same schema, same
  parameter assignment, differing only in the created objects), the later one can be removed and
  its objects replaced by those of the earlier one; the result is a shorter plan.
- *Lemma 3*: a solvable task has a *simple* plan (no redundant actions).
- *Theorem 4*: DeleteFree-ObjCreation-PlanEx is undecidable, by reduction **from AtomInChase**:
  one schema per rule (`params = X`, `fresh = Y`, `pre = body`, `add = head`), `I = F`,
  `G = {q(c)}`. Applying an action is "an oblivious application of a rule in the chase, where the
  database corresponds to the state"; simple plans are exactly chase sequences. The
  correspondence is one-to-one in both directions.

**Decidable fragments.** The paper proves none. Its "Discussion" says: (i) delete-free planning
with infinitely many constants (Erol et al. 1995) and delete-free numeric planning (Hoffmann 2003)
are decidable, delete-free planning with function symbols is not; (ii) because of the one-to-one
correspondence, decidable Datalog± fragments carry over, and it names "fragments ... for which
the chase is guaranteed to terminate (Calì et al. 2010; 2013) ... usually based on the structure
of the rules (e.g., guarded or linear rules)" as the first thing to study. ([lit] remark: guarded
and linear rules give decidable entailment *without* chase termination; the termination classes
are the acyclicity notions of section 3. The paper's sentence blurs the two.)

**What it says about heuristics ("And Now?").** "Computing heuristic based on relaxed plans is
undecidable for tasks with object creation." Two concrete proposals: relax further by assuming
(a) all created objects are homomorphic, or (b) "objects created by a same action schema are
homomorphic", which bounds the number of objects; related to Horčík, Fišer, Torralba (2022),
"but here we would restrict homomorphisms just for the fresh objects". And (c) adapt Datalog±
model-computation algorithms where the encoded task falls into a decidable class.

**[P24], for the semantics.** Thm 1: plan existence undecidable (Turing machine); Thm 2:
semi-decidable; Thm 4: bounded plan length decidable; Thm 5: state-bounded tasks decidable.

Not in the paper: weak/joint acyclicity, the restricted or core chase, costs, any algorithm.

## 2. What our implementation is, in chase terms [own]

Code facts (`datalog.cc`, `skolem.{h,cc}`, `weighted_grounder.cc`, `compile_types.py`):

- Every schema becomes `action-i(params) ← positive preconditions` (weight = action cost) plus
  one rule `effect ← action-i(params)` (weight 0) per add effect. Negated preconditions and
  (in)equalities are dropped. Types are unary predicates `type@T`: a typed parameter adds a body
  atom, a fresh variable adds head atoms `type@T(v)` for its type and all supertypes (also
  `type@object` in untyped domains, which makes `type@object` a fluent there).
- A fresh variable in a head is replaced by the generic constant of `(schema, fresh var)`.
  `WeightedGrounder::project` rewrites it to `Skolem::intern(placeholder, action-atom arguments)`:
  the term `f_{a,v}(all parameters of a)`, interned globally. If the nesting depth exceeds
  `w1_skolem_depth` the *whole term* collapses to the generic constant (depth `INF`, so anything
  built on it collapses too).
- `w1_skolem_scope=static` gives terms only to schemas all of whose parameters occur in a
  positive static precondition (a static `type@T` counts). `p2-skolem-mask` drops parameters
  that occur in no effect (deletes included) and only in unary static preconditions.

So:

| our setting | chase notion |
|---|---|
| terms over **all** parameters | Skolemisation over all universal variables = the **oblivious chase** of [P25], one null per `<r,h>`. Lemma 2 is precisely the statement that this loses nothing. |
| `p2-skolem-mask` | a partial step towards the **semi-oblivious (Skolem) chase**, whose terms range over the *frontier* (variables shared by body and head) only |
| depth cut + generic constant | a homomorphic image of the chase: depth-`d` term abstraction with one sink per function symbol |
| `w1_skolem_depth=0` | proposal (b) of [P25]: one object per (schema, fresh variable) |
| `scope=static` | a sufficient test for "no null can reach a parameter of this rule", i.e. rank 0 in the dependency graph of section 3 |
| nothing | the **restricted chase** (fire only if the head is not already satisfied), the core chase, any acyclicity test |

**Soundness chain.** Let `E` be the exact all-parameter Skolem chase of the current state with
costs (cost of a fact = cheapest derivation under max or sum).
1. `E` is the relaxed task: by Lemma 2/3 some relaxed plan is simple, and the removal/renaming
   argument never increases cost, so `h^max(E) = h^max(Π+)` and `h^add(E) = h^add(Π+)`
   (the cost version is my extension; the lemma is stated for length).
2. Any map `δ` from terms to terms that sends `f_{a,v}(…)` to itself or to a coarser constant of
   the same `(a,v)` induces a homomorphism `E → S` onto what the grounder computes (define
   `ĥ(f(t)) = δ(f(ĥ(t)))` bottom-up). Rules are positive and constant-preserving, so every
   derivation maps to a derivation of no greater cost. Hence all bounded variants are
   over-approximations of relaxed reachability, `h^max(S) ≤ h^max(Π+) ≤ h+ ≤ h*`, and `h = ∞`
   is a real dead end. The only requirement is that `δ` is a function within one evaluation.
3. Therefore h^max over any variant below is **admissible** provided `p2-create-penalty=0` and
   action costs are unchanged. h^add/h^ff are inadmissible as always.

**A cut-off that follows from costs.** A creating action with a term `t` among its arguments
needs a body fact that mentions `t` (at least `type@…(t)`), so `cost(f(…t…)) ≥ cost(t) + w(a)`.
If every creating schema has positive cost (true in all eight domains), the facts of cost `≤ C`
only contain terms of depth `≤ C / w_min`, a finite set. Consequence: the cheapest-first grounder
**without any depth bound terminates whenever the goal is relaxed-reachable, with the exact
value**; it diverges exactly on relaxed-unsolvable states with an infinite chase. This is
Theorem 4 seen from the algorithm: the relaxation is semi-decidable, and a cost bound `B` (collapse
terms born above `B`) yields "exact if `h ≤ B`, a lower bound `> B` otherwise". Depth is the wrong
knob in principle; in practice the number of terms within the bound still decides feasibility.

## 3. Chase variants and termination tests [lit], applied to planning tasks [own]

**Variants.** *Oblivious*: one null per body match. *Semi-oblivious / Skolem*: one null per
frontier instantiation. *Restricted (standard)*: apply `<r,h>` only if `h` does not extend to a
match of the head in the current instance ("reuse before create"); order-dependent, results are
homomorphically equivalent to the others and usually much smaller. *Core chase*: additionally
retracts to a core after each round; smallest result, terminates whenever a finite universal model
exists, but each core step is expensive (not usable per state). All agree on constant-only atoms,
so for *reachability* the choice is purely one of size.

**Pieces.** A head `∃r1,r2. P(r1,a) ∧ Q(r2,b)` splits into independent pieces (connected
components of head atoms linked by existential variables). Each piece is its own rule with its
own frontier: `f1(a)`, `f2(b)` instead of `f1(a,b,…)`, `f2(a,b,…)`.

**Tests**, all polynomial in the *schema* (not the instance), on positions `p[i]`:
- *Weak acyclicity* (WA): edge `π → π'` if a frontier variable occurs in the body at `π` and in
  the head at `π'`; special edge `π ⇒ ρ` from every body position of a frontier variable to every
  position of an existential variable of the same rule. WA = no cycle through a special edge.
  Guarantees termination of the semi-oblivious and restricted chase. The oblivious chase needs
  *rich acyclicity*: special edges start at the positions of **all** body variables.
- *Joint acyclicity* (JA): for an existential variable `y`, `Mov(y)` is the least set containing
  the head positions of `y` and, for every rule and frontier variable `x` whose body occurrences
  **all** lie in `Mov(y)`, the head positions of `x`. Edge `y → y'` if the rule of `y'` has a
  frontier variable with all body occurrences in `Mov(y)`. JA = this graph on existential
  variables is acyclic. Strictly more general than WA; it is exactly where PDDL types pay off,
  because the `type@T` body atom of a parameter is a position nulls of another type never reach.
- *Model-faithful acyclicity* (MFA): run the Skolem chase and stop when a *cyclic term* appears
  (a function symbol nested inside itself). More general again; costs a chase.

The JA graph gives each fresh variable a **rank** (longest path into it); in a JA task every
term has depth `≤ rank + 1` and no bound is needed.

### The eight domains

Creating rules after type compilation; "nulls" = size of the semi-oblivious chase with pieces.

| domain | creating rule(s) (frontier of the piece) | WA | JA | all-param terms finite | nulls in the exact chase |
|---|---|---|---|---|---|
| cluster-management | `add-node(k)`: `∃n space-available(n,k)` ← `MAX-SPACE-CAPACITY(k)` — `{k}` | yes | yes | yes | #capacity constants (1) |
| logistics-company | `buy-truck(l)`: `∃t at(t,l), has-space(t)` ← `headquarters(l)` — `{l}` | yes | yes | yes | #headquarters |
| settlers | `build-train(p,c,n)`: `∃v is-at(v,p), is-train(v), space-in(v,N5), available(r,v,N0)…` ← `available(iron,p,c), DOUBLE-SUCC(n,c)` — `{p}` | **no** | yes | yes | #places (all-param: × up to 19 iron levels) |
| comm-ring | `addition-axiom(b,c)`: `∃a issum(a,b,c)`; `multiplication-axiom(_,b,c)`: `∃a isprod(a,b,c)`; `additive-inverse-axiom(z,a,_)`: `∃i issum(z,a,i), inv(a,i), inv(i,a)` ← `iszero(z)` | no | no | no | **infinite** |
| cutting-stock | `buy-rod(l)` `{l}`; `cut(r,l,a,b)`: `∃r1 has-length(r1,a)` `{a}`, `∃r2 has-length(r2,b)` `{b}`; `weld(r1,r2,a,b,l)`: `∃r has-length(r,l)` `{l}` | yes | yes | **no** | ≤ 4·#lengths |
| graph-coloring | `new-color()`: `∃c available(c)` — `{}` | yes | yes | yes | 1 |
| relay-network | `build-relay(s,k)`: `∃n at(n,s), free-ports(n,k)` ← `BUILDABLE(s), RELAY-PORTS(k)` — `{s,k}` | yes | yes | yes | #buildable × #relay-port values |
| staffing | `hire-specialist(s,k)` `{s,k}`, `hire-generalist(k)` `{k}` | yes | yes | yes | #skills·#spec-cap + #gen-cap |

Details that matter:
- **settlers**: the place `p` and the new vehicle both sit at `available[1]` (both are `store`s),
  so `available[1] ⇒ available[1]` is a special self-loop: not WA. JA holds because `p` also
  occurs in `type@place[0]`, which is not in `Mov(v)`. `scope=static` already gives terms, but
  over `(p, curr-iron, next-iron)`: up to 19 copies of the same train per place
  (`p2-skolem-mask` keeps the two numbers, they occur in effects). The frontier of the piece is `{p}`.
- **cutting-stock**: the consumed rod `r` of `cut`/`weld` is not in the frontier, so the
  semi-oblivious chase is finite and tiny, while the all-parameter terms nest forever (not richly
  acyclic). Today these schemas get generic constants. No rule joins two atoms on the same rod,
  so generic constants and exact terms give the same costs here; the gain is zero for h, the
  domain is simply insensitive.
- **comm-ring**: `type@object[0] ⇒ type@object[0]`; cyclic terms `f_add(f_add(a,b),c)`. The
  universal model is the term algebra of a free commutative ring; no chase variant terminates,
  the core is infinite too. Still: the frontier of the inverse rule is `{z, a}` with `z` a zero,
  about *n* terms, against *n²* for sums and products; and the restricted chase blocks
  `−(−a)` (witness `a`), sums that exist through `swap-sum`/`add-zero`, products with the identity.
- Chase sizes in facts: logistics `#HQ·(#loc + #pkg)`; settlers about `#places·(#places + 111)`;
  relay `O(N²)` for `link`/`connected` with `N = nodes + nulls`; staffing `nulls·(#skills + #counts)`;
  cutting-stock one `has-length` atom per null; cluster `#numbers + #files` per node.

**Summary.** Seven domains have a finite exact chase. In five (cluster, logistics, relay,
staffing, graph-coloring) the current default already computes it; settlers computes it with
redundant copies; cutting-stock falls back to generic constants without losing h; comm-ring is the
only genuinely infinite case. The chase view therefore mostly *explains* the default and shows
where it wastes work; it does not uncover a much stronger relaxation for these benchmarks.

## 4. Heuristic designs, ranked

### D1. Piece-frontier Skolem terms (`chase-frontier=1`) — benefit: medium, cost: small
*Definition.* `f_{a,v}` takes only the parameters occurring in add effects of the piece of `v`
(head atoms connected to `v` through fresh variables, type atoms included).
*Well-defined.* Fewer terms than now, same cut-offs.
*Exactness.* Terms with equal frontier values have isomorphic birth atoms; the merged term
carries the cheapest of their costs. h^max and h^add of the untruncated program are unchanged.
*Code.* `Skolem`: a mask per placeholder instead of per schema; `intern` reads it; depth is then
computed over frontier arguments only, so non-frontier created arguments (cutting-stock) no longer
force a collapse. Grounder untouched.
*Addresses.* "n²–n³ terms": settlers ×19 fewer trains; comm-ring `multiplication-axiom` n³ → n²
and inverse → n; cutting-stock becomes exact.

### D2. Dominance-blocked creation = restricted chase in cost order (`chase-restricted=1`) — benefit: medium (large with a creation penalty), cost: medium
*Definition.* When the atom `action-i(θ)` of a creating schema is processed with cost `c`, a
piece with fresh variable `v` is *blocked* if some object `o` (real or Skolem) has every head atom
of the piece, with `v := o`, already derived at tentative cost `≤ c`. Blocked pieces emit nothing.
*Why lossless.* Tentative costs are upper bounds of final costs, so the witness really dominates.
Map the blocked null to `o` (and terms over it recursively): by induction on derivations every
fact of the unblocked program has an image of no greater cost, under max **and** sum, because the
rules are positive. The values of h^max/h^add are identical with and without blocking; with
truncation the argument of section 2 still gives soundness. This is the answer to "is the
restricted chase a sound over-approximation": for reachability always; **for costs only because
the grounder processes facts cheapest-first**. A restricted chase in arbitrary order can block a
cheap creation with an expensive witness and overestimate, which would break h^max admissibility.
*Effect.* (i) Smaller programs wherever idle created objects exist. (ii) With
`p2-create-penalty=K` the creating atom has cost `c+K`, so any witness reachable within `K`
blocks: the relaxation becomes "create only what cannot be reused", and Skolem trucks disappear
from logistics states that own a truck. Expected to cut the 10–20 ms evaluations reported in
`oc-p1-report.md`; unmeasured. (iii) FF relaxed plans and preferred operators stop proposing
creations that an existing object makes redundant. (iv) comm-ring: blocks `−(−a)` and existing
sums, which makes depth 2 for the inverse affordable.
*Note.* It does not change h on its own; "the relaxation ignores reuse" is not literally true,
since cheapest derivations already use existing objects. What is missing is a *preference*, which
is the penalty; blocking makes the penalty cheap to evaluate.

### D3. Acyclicity analysis decides where terms are exact (`chase-scope=acyclic`) — benefit: small–medium, cost: small
*Definition.* At initialisation build the JA graph on fresh variables from the schemas (positive
preconditions incl. `type@`, add effects, axioms as plain rules). Fresh variables not on or
behind a cycle get exact frontier terms with no depth limit; `scope=static` is the special case
"rank 0 by static bodies". Variables on a cycle keep the depth policy (D4). Print the verdict
(`chase-report=1`).
*Terminating.* JA bounds term depth by the rank. A term budget (`chase-max-terms`, per
evaluation, collapse new terms once exceeded; `δ` stays a function if terms already issued in the
evaluation are kept) guards against large but finite cases.
*Addresses.* Replaces a syntactic guess by a proof; on the benchmarks it changes cutting-stock
(exact) and makes settlers/typed domains independent of static-ness. Candidate (c), "depth per
schema from the rank", is subsumed: acyclic variables need no bound at all.

### D4. Collapse only on the cycle, and only the offending argument (`chase-cycle=symbol`, `chase-arg-trunc=1`) — benefit: unclear, cost: medium
*Definition.* (i) MFA-style: collapse `f_{a,v}(…)` only if an argument already contains a symbol
of the same strongly connected component of the JA graph more than `chase-cycle-unfold` times.
(ii) Truncate the *argument*, not the term: `f(a, g(b))` becomes `f(a, g*)` instead of `f*`
("the inverse of some product" stays distinct from "the inverse of `a`").
*Terminating.* Finitely many symbols, bounded nesting per component; at most
`(n + #generic)^arity` terms per symbol with (ii).
*Sound.* Both are term maps as in section 2.
*Limits.* comm-ring is one big component: (i) alone degenerates to depth 1 for all schemas, the
configuration measured at 1.3–10 s per evaluation. The cost there is the joins over an `n²`
universe (`refactor-sum` has six variables), not the number of terms. So D4 needs D5.

### D5. Term granularity per fresh variable by estimated cardinality (`chase-term-budget=N`) — benefit: targeted at comm-ring, cost: small after D1
Give parameter terms to a fresh variable only if the number of frontier instantiations in the
initial state (product of the smallest body-atom extensions covering the frontier) is `≤ N`.
comm-ring: inverse (≈ n terms) yes, sum/product (n²) no. This removes "the one inverse is
everybody's inverse" at linear cost, which neither `static` nor `all` can express. Sound by
section 2.

### D6. Cost-bounded instead of depth-bounded collapse (`chase-cost-bound=B`) — benefit: small, cost: small
From section 2: collapse a term iff its birth cost exceeds `B`. Guarantee: h is exact for the
relaxation whenever `h ≤ B`. Useful mainly as the principled default for cyclic components.

### From the paper
(a)/(b) of "And Now?" are depth 0 and are implemented. (c) "use decidable Datalog± classes": the
natural class here is *weakly guarded* rules (one body atom contains all variables that can hold
nulls), which holds in logistics/cluster/settlers/relay/staffing and would justify collapsing nulls
by the *type* of their guard atom. Since those domains are already acyclic it buys nothing now;
recorded as a direction for domains that are cyclic but guarded.

Not recommended: a core chase per state (cost), and unconditional restricted blocking in
non-cost order (unsound for h^max).

## 5. Implementation plan for D1 + D3 and D2

### 5.1 D1 + D3 (`skolem.{h,cc}` only, plus one line in `action_predicate_removal.h`)

Data, per placeholder (extend `Skolem::Constant` or add parallel vectors indexed by
`placeholder - BASE`):
```
std::vector<char> frontier;   // size = #parameters of the schema; 1 = argument of the term
int piece;                    // id of the head piece within the schema
int rank;                     // JA rank, or INF_DEPTH if on/behind a cycle
bool parameter_terms;         // replaces schema_uses_parameters[schema]
```
`Skolem::initialize`:
1. For each creating schema: union-find over fresh variables co-occurring in a positive effect
   atom → pieces. `frontier[i] = 1` iff parameter `i` occurs in a positive effect atom that
   mentions a fresh variable of the piece.
2. Positions = `(predicate, argument index)`. `Mov(y)`: start with the positions of `y` in
   positive effects; iterate over all schemas and axioms: if every occurrence of a parameter in
   positive preconditions lies in `Mov(y)` (a parameter with no positive precondition counts as
   "all"), add its positive-effect positions. Fixpoint; sizes are tiny.
3. Edge `y → y'` iff some **frontier** parameter of the piece of `y'` has all its
   positive-precondition occurrences in `Mov(y)`. Tarjan; `rank` = longest path, `INF_DEPTH` for
   variables in or reachable from a non-trivial component or self-loop.
4. `chase-scope`: `static` (today's test, evaluated on frontier parameters only), `all`,
   `acyclic` (`parameter_terms = rank < INF_DEPTH`, or today's depth rule otherwise).
5. `chase-report=1`: print per fresh variable its frontier, `Mov`, rank and the verdict.

`Skolem::intern(placeholder, args)`: take the mask from the placeholder
(`chase-frontier=1`) instead of `irrelevant_parameter[schema]`; skip the depth test when
`rank < INF_DEPTH` and `chase-scope=acyclic`; otherwise unchanged. `resolve`, `name`, `matches`
already handle masked (`-1`) arguments. `uses_parameters(schema)` becomes "any placeholder of the
schema has `parameter_terms`"; a schema with mixed pieces works because the mask is per placeholder.

Params: `chase-frontier` (0/1), `chase-scope` (`static|all|acyclic`), `chase-max-terms`
(0 = off), `chase-report`. Defaults reproduce today's behaviour.

### 5.2 D2 (`weighted_grounder.{h,cc}`, `datalog.cc`, `action_predicate_removal.h`)

Keep the action/effect rule pair for **every** creating schema when `chase-restricted=1` (today
only for parameter-dependent ones), so the grounder sees `action-i(θ)`.

Data in `WeightedGrounder` (built in `create_rule_matcher`):
```
struct PieceAtom { int predicate; std::vector<int> source; };  // per position: parameter index >= 0,
                                                               // -1 = the fresh variable, -2-c = constant c
struct Piece { std::vector<PieceAtom> atoms; int anchor; };    // anchor = atom with most bound positions
std::vector<int> piece_of_rule;                   // effect rule index -> piece id, -1 otherwise
std::vector<Piece> pieces;
std::vector<std::vector<int>> anchors_of_predicate;  // predicate -> pieces anchored on it
// per evaluation, cleared in ground():
std::vector<phmap::flat_hash_map<GroundAtom, small_vector<int,2>, TupleHash>> witnesses; // per piece:
                                                  // bound anchor arguments -> candidate objects
phmap::flat_hash_map<std::pair<int,int>, char> verdict;  // (action fact index, piece) -> blocked?
```
Only pieces with exactly one fresh variable are handled; others are never blocked.

Grounder loop (`ground()`):
1. *Feeding the index.* Where a fact becomes known (state facts, `improvable_edb`, and the
   `id != HAS_CHEAPER_PATH` branch for a newly inserted fact): for each piece anchored on its
   predicate whose constants match, append the object at the fresh position to
   `witnesses[piece][bound arguments]`.
2. *The check.* In the rule loop, before `project(...)`, if `piece_of_rule[rule_index] >= 0`:
   `current_fact` is `action-i(θ)` with cost `c`. Look up `verdict`; if absent, compute: for each
   candidate `o` in `witnesses[piece][θ restricted to the anchor]`, build each other atom of the
   piece with `v := o` and probe `reached_facts`; `o` is a witness iff every atom is present with
   stored cost `≤ c`. If a witness exists, `continue` (skip this effect rule). All effect rules
   of the piece share the verdict. The entry is keyed by the fact index and recomputed if the
   action atom is popped again with a lower cost.
3. Head atoms are derived predicates by construction, so their facts are always in
   `reached_facts` (the persistent-base shortcut never applies to them). Materialised action atoms
   of static-bodied creators (static stratum) go through the same loop and need no special case.
4. The comparison uses stored (tentative) costs, so it is valid under the `f = g + outside` queue
   order as well.

Costs and achievers: nothing to propagate. A blocked piece creates no fact; every consumer is
reached through the witness's own facts, whose achievers describe a real derivation. h^add/h^max
are unchanged by construction; h^ff changes only through tie-breaking (it loses redundant
creating actions), and `last_plan_creates_objects`/preferred creation follow automatically.

Alternative encoding considered: a Datalog rule `sat_p(frontier) ← piece atoms` and one hash probe
per creation. Rejected as the first version: its cost must be max-aggregated even under h^add
(with sums the `−(−a)` witness of comm-ring is missed), and its auxiliary predicates need a finite
outside cost or their joins never run.

Params: `chase-restricted` (0/1), `chase-restricted-check` (debug: evaluate each state with and
without blocking and abort if h^max or h^add differ).

### 5.3 Tests (tiny PDDL under `dev/domains/`, entries in `dev/run-tests.py`)

1. **frontier**: `make(?x ?junk)` with `:new ?o (owned ?o ?x)`, 5 objects. Expect 5 interned
   terms with `chase-frontier=1`, 25 without; identical h^add/h^max on every state of a blind run.
2. **pieces**: the `cut` schema alone. Expect terms `f1(a)`, `f2(b)`; `chase-report` prints
   WA-style verdict "acyclic, rank 0" although the rod parameter is a created object.
3. **JA but not WA**: two-place settlers fragment (`build-train`, `move-train`, `load`). Expect
   "jointly acyclic", one train term per place, no generic constant in any derived fact.
4. **cyclic**: Example 1 of [P25] (`next(0,1)`; `∃z next(y,z) ← next(x,y)`) plus
   `reach5 ← next` chain of length 5, unit costs. Expect: verdict "cyclic"; h^max = 5 with
   `chase-cost-bound ≥ 5` or depth ≥ 5; a smaller, still positive value with depth 0; and `∞`
   (terminating) for a goal atom over a predicate no rule derives.
5. **reuse**: one headquarters, a truck with `has-space` already there. With
   `chase-restricted=1` no fact mentions a Skolem truck (dump via `p2-dump-facts`); with the truck
   five moves away and creation cost 2 the Skolem truck exists. `chase-restricted-check=1` passes
   on logistics p01–p03, comm-ring `zero-sum`, cutting-stock p01 (single runs of seconds).
6. **inverse**: comm-ring fragment with the three inverse schemas and `swap-sum`, depth 2,
   h^max. Expect no term `f_inv(z, f_inv(z,a))` when blocking is on.
7. **penalty interaction**: test 5 with `p2-create-penalty=100` and the truck 50 moves away:
   no Skolem truck.

### 5.4 Experiments to run once the machine is free
`lazy-po ff` with the P2 recommended switches, ± `chase-frontier`, ± `chase-restricted`, on all
eight domains; report ms/evaluation and facts per evaluation (cumulative counters exist in the
grounder) besides coverage. Prediction: settlers and large logistics evaluations get cheaper,
h values identical except through FF tie-breaking; comm-ring only moves with D5.

## 6. Open points / not verified
- No run was made; the "×19 trains" in settlers and all speed claims come from reading the code.
- Lemma 2 is about plan length; the cost version and the "cost-ordered restricted chase is
  exact" claim are my proofs, sketched above, not from the paper.
- The acyclicity definitions are from memory of the literature; the classification of the eight
  domains was done by hand on the PDDL files and the type compilation in `compile_types.py`.
- Axioms with negation (relay-network, quantified goals) are outside the positive fragment of
  [P25]; the Datalog program drops negated literals, so the homomorphism arguments apply to the
  program as built, not to the stratified semantics.

## 7. Implementation status (branch `chase-heuristics`)

Implemented, all opt-in: D1 `chase-frontier=1`, D3 `chase-scope=acyclic` (`chase-report=1` prints
the analysis without changing anything), D2 `chase-restricted=1` with the debugging switch
`chase-restricted-check=1`. Tests: `dev/domains/object-creation-chase-{frontier,ja,cyclic,reuse}`.

Where the code differs from sections 4 and 5:
- **`chase-scope=acyclic` without `chase-frontier`.** Joint acyclicity only bounds the terms of the
  semi-oblivious chase. With terms over all parameters the edge test uses every parameter (the
  oblivious, "rich" variant), so e.g. `cut`/`weld` stay cyclic unless `chase-frontier=1` is given.
- **Empty frontier.** The generic constant is the exact nullary term; with `chase-frontier=1` it
  gets depth 1 instead of infinite depth. No action predicate is kept for it.
- **D2, witness test.** Piece atoms whose predicate occurs in no rule body are ignored. Otherwise
  no initial object of a typed task could be a witness: created objects get `type@object`, initial
  typed objects do not. Nothing is derivable from such atoms, so the argument of D2 is unaffected.
- **D2, values.** "h^add/h^max unchanged" holds for untruncated terms only. With generic constants
  or truncated terms blocking can *raise* the value (comm-ring: h^max 3 -> 4, h^add 6 -> 8 on one
  state): the blocked instance no longer feeds the conflated constant. The blocked program is still
  a homomorphic image of the exact relaxation (map each exact term to the object its creation
  yielded or was blocked by), so h^max stays admissible. `chase-restricted-check` therefore aborts
  only if a value drops and counts the evaluations where it rises.
- **D2, data structures.** Pieces are read off the kept effect rules instead of the schemas; the
  verdict is cached per queue pop, not in a hash map.
- **D2 and `p2-create-penalty`.** Test 7 is vacuous: with the penalty the creating atom costs more
  than the goal and is never expanded, with or without blocking.
- Not implemented: `chase-max-terms`, D4-D6, test 6 (comm-ring fragment; checked on the benchmark
  instances instead).

Observed (single small runs, machine busy): identical initial values in all eight domains except
comm-ring with D2; settlers terms per place instead of per (place, iron levels); D2 removes about
40% of the grounder's atoms in settlers and comm-ring. Keeping the action predicates of `cut`/`weld`
(needed by D1 and D2) changes the extracted relaxed plans in cutting-stock exactly as the existing
`w1_skolem_scope=all` does: lazy-po + ff needs 4012 instead of 65 evaluations on p03.
