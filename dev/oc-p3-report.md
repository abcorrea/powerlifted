# P3 report: validator, garbage collection, lazy-po starvation, quantified goals

No behaviour change without the new switches. `run-tests.py`: only the usual "plan was not validated" failures (no VAL). No domain file or generator changed.

## 1. Validator
`dev/oc-validate.py` covers the whole fragment: derived atoms are recomputed before every precondition/goal check by a naive stratified fixpoint (negation as failure; stratification asserted), negated literals, (in)equalities, hidden parameters by backtracking. Still naive Python; mutation-tested. Every plan of every run below was replayed: **1498 plans, 0 invalid**.

## 2. Garbage collection: `--param p3-gc=1` (implies sym-canonical)
`src/search/symmetry/garbage.{h,cc}`; the full argument is in the header.
- *Birth predicate*: unary, not static/derived, never deleted, only added for fresh variables (type predicates, tags). An object's *birth set* is fixed at creation.
- A rule variable (action precondition incl. hidden parameters and type atoms; axiom body) is *anchored* if it occurs in a positive literal over a predicate that is neither `=` nor a birth predicate. Negated literals and inequalities never anchor.
- A birth set B is *collectable* iff every variable of every rule is anchored or has a positive birth literal outside B. An object is *garbage* iff all its atoms are birth atoms and its birth set is collectable.
- Soundness: no rule instantiation can use a garbage object (statics hold only original objects; no derived atom mentions it, by induction over strata); negated literals of the other instantiations do not mention it; effects only mention parameters and fresh objects, so it stays garbage. States with and without it are bisimilar, costs preserved.

Verdicts: rods, nodes (cluster, relay), trucks, settlers vehicles collectable; comm-ring (untyped parameters), colours (`paint` binds `?c` only by birth atoms) and workers (an axiom head variable occurs only negated) not. Objects actually die only in cutting-stock; elsewhere expansions equal sym-canonical. With no collectable set the canonicalizer is untouched, otherwise it costs one pass over the birth relations: **it can be on by default with sym-canonical.** Limit: useless objects that keep a non-birth atom (worker with capacity 0) are not detected.

Blind A* on cutting-stock p01: 876 registered states -> 66, cost 16. New tests in `run-tests.py`; `sym-check.py` has a `gc` variant.

## 3. Why lazy-po loops
`LazySearch::get_top_node` never increments `priority_regular`: the regular list is served only when the preferred list is **empty**. On p01, after buy/cut/ship the only way on is a non-preferred `buy-rod` (the relaxed plan welds leftovers), while cut -> weld -> cut cycles produce new preferred states (same rods, more dead objects) forever. Boosting and creation preference are not the cause.

Fixes: (a) `p3-gc` turns the cycle into a duplicate, the preferred list drains (p01: 12 expansions). (b) `--param p3-alt=1`: the list with fewer pops is served, progress credits the preferred list 1000 pops. Alone: 8/15 on cutting-stock (p01 after 2021 expansions); identical expansions to the default on the other seven domains at 10s.

## 4. graph-coloring and staffing
Cause: the goal `forall (?v) (painted ?v)` becomes one negated derived atom, so goalcount is 0/1 and FF is 0: **every configuration searches blind**. sym-canonical merges interchangeable colours/workers (graph-coloring p03 gbfs 14698 -> 2978 expansions, staffing p05 30646 -> 3106; coverage 4 -> 5) but stays blind; 60s gives 6 and 5.

Remedy: translator option `--expand-goal-quantifiers` turns a universal goal quantifier into a conjunction over the task's objects when no object of that type or a subtype can be created.

| 10s (60s) | graph-coloring | staffing |
|---|---|---|
| gbfs-gc | 4 (6) | 4 (5) |
| gbfs-gc + expanded goal | 15 (15) | 15 (15) |
| lazy-po-ff + expanded goal | 12 (13) | 14 (15) |
| bfws1-sig + expanded goal | 15 (15) | 15 (15) |

Expansions drop to tens (p03: 14698 -> 13). Worse: plans are greedy (gbfs-gc graph-coloring p01 25 -> 35, staffing p04 27 -> 32).

## Results (coverage; yannakakis, 4 jobs)

| 10s | cluster | comm | logist | settl | cutting | graph | relay | staff | total |
|---|---|---|---|---|---|---|---|---|---|
| gbfs-gc | 4 | 2 | 5 | 4 | 12 | 4 | 9 | 4 | 44 |
| gbfs-gc-sym = + p3-gc | 4 | 2 | 6 | 4 | 15 | 5 | 9 | 5 | 50 |
| gbfs-ff / + p3-gc | 4 | 2 / 3 | 6 | 3 | 10 / 15 | 4 / 5 | 13 | 3 / 5 | 45 / 54 |
| lazy-po-ff | 20 | 4 | 11 | 5 | 2 | 4 | 15 | 3 | 64 |
| lazy-po-ff-sym | 20 | 5 | 10 | 5 | 4 | 5 | 15 | 5 | 69 |
| lazy-po-ff + p3-alt | 20 | 4 | 10 | 5 | 8 | 4 | 15 | 3 | 69 |
| lazy-po-ff + p3-gc | 20 | 4 | 11 | 5 | 14 | 5 | 15 | 5 | 79 |
| lazy-po-ff + p3-gc + p3-alt | 20 | 5 | 11 | 5 | 14 | 5 | 15 | 5 | 80 |
| bfws1-sig / + p3-gc | 16 | 2 | 16 | 5 | 15 | 4 / 5 | 9 | 4 / 5 | 71 / 73 |

| 60s | cluster | comm | logist | settl | cutting | graph | relay | staff | total |
|---|---|---|---|---|---|---|---|---|---|
| lazy-po-ff | 20 | 5 | 12 | 5 | 2 | 6 | 15 | 5 | 70 |
| + p3-gc / + p3-gc + p3-alt | 20 | 5 | 13 / 14 | 5 | 15 | 6 | 15 | 5 | 84 / 85 |

With the expanded goal, lazy-po-ff + p3-gc + p3-alt reaches 96/135 at 10s.

Cutting-stock: sym-canonical alone lets gbfs solve 15/15 but canonicalizing many tied dead rods is slow (p14: sym 787 exp 5.2s, gc 705 exp 0.2s), and lazy-po still loops. lazy-po-ff + p3-gc: p12 77/464, p14 109/3888, p15 only at 60s (139/32523). Outside cutting-stock, costs on commonly solved instances are unchanged. Poor quality: gbfs-ff + p3-gc p13 costs 264 (gbfs-gc 103). gbfs-gc at 60s on the new domains: cutting 13 -> 15, relay 9 -> 10 with p3-gc. Coverage losses are only instances at the time limit (logistics p11).

Suggested default for object-creation tasks: `p3-gc=1`, `p3-alt=1`, `--expand-goal-quantifiers`. Not done: capacity/negation-aware heuristics.

`sym-check.py --variants gc,sym` (2s, 8 domains): 2430 runs, 293 compared with plain (bfs length, A* cost, registered states), 0 errors. Raw tables: `dev/oc-p3-results.txt`.
