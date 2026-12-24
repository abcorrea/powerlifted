# P2 report: settlers and comm-ring

`dev/run-tests.py` 205/205 (with VAL). Numbers: `dev/oc-bench.py --validate`, yannakakis, 3 jobs on 4 cores; every plan replayed by `dev/oc-validate.py`, 0 invalid.

## Diagnosis

Both domains failed mainly because of two bugs in the Datalog program behind add/ff/hmax/rff, not because of the delete relaxation as such.

1. **Constants in rule bodies** (`normal_form.h`). A body atom with a constant was replaced by an auxiliary atom that dropped every variable after the first constant: `available(stone, ?p, ?n)` became the nullary "some stone exists somewhere". Settlers has the resource first in every precondition, so resources were invisible: p03 had h0 = 9 (relaxed plan = the 4 goal-achieving actions) for a plan of cost 123. Fixed: h0 = 101. Standard PDDL is affected too (h0 = 9 on settlers-standard-pddl).
2. **Repeated head variables** (weighted grounder). `equal(?a, ?a)` filled one position and left the other unbound, so comm-ring's relaxation derived arbitrary equalities: h0 = 4 on every unsolved instance, plans cost 9-19. The bug also makes the heuristic unsafe: `dev/domains/object-creation-p2` is solvable but default lazy+ff reports "Initial state is unsolvable".

Other measurements, reference configs:
- comm-ring: 190-265 successors per expansion, almost all creations. bfws: 1.4 ms/expansion, out of memory (2.9 GB at 6.3M generated nodes, 33k expansions). lazy-po+ff: flat h = 4.
- comm-ring barely needs objects. Compiling the monotone actions (32 of 35) into axioms (`dev/oc-monotone-compile.py`, diagnosis tool) shows 11 of 15 goals are in the creation-free closure of the initial state and 3 need one creation. Without creation actions the fixed FF is near exact (double-zero-prod: h0 = 13, plan 10, 13 expansions). Generic Skolem constants spoil this: the one "inverse" constant is everybody's inverse, giving shortcut relaxed plans (h0 = 6) and evaluations taking seconds.
- settlers after the fix: 7 instances stay unsolved. Each makes its last h improvement within 13 s (45-222 expansions; ~15 successors/expansion, ~4 ms/evaluation) and then sits on a plateau. p06 at h = 8: the relaxed plan loads the train once and unloads four times; counters consumed by deletes are still invisible. Their solvability is not established (the standard-PDDL versions also time out at 60 s); all 15 comm-ring instances are solvable (solved below).

## Implemented (all opt-in via `--param`, nothing changes by default)

- `p2-constfix=1`: both Datalog fixes.
- `p2-create-penalty=K`: creating schemas cost K more in the relaxation. Cheapest-first grounding then exhausts creation-free derivations before touching Skolem constants, and relaxed plans create only what they must.
- lazy search: `p2-defer-create=1` does not generate creating successors while the relaxed plan creates nothing (released when the open lists run empty: complete); `p2-eager-create=1` evaluates creating successors on generation and prefers those that lower h.
- `p2-skolem-width=W` (at most W distinct Skolem terms per relaxed fact, generic-constant fallback) and `p2-skolem-mask=1` (terms ignore irrelevant parameters), for `w1_skolem_scope=all`.
- `p2-dump-rp` and friends: diagnosis. Test `object-creation-p2-01`.

## Results: coverage (sum of costs)

10 s:

| config | cluster | comm-ring | logistics | settlers | total |
|---|---|---|---|---|---|
| lazy-po ff (before) | 20 (989) | 4 (14) | 11 (422) | 5 (101) | 40 |
| + constfix | 20 (989) | 6 (25) | 11 (422) | 12 (782) | 49 |
| + penalty 100 | 20 (989) | 11 (86) | 12 (727) | 13 (902) | 56 |
| + defer only | 20 | 11 | 13 | 13 | 57 |
| + eager only | 20 | 8 | 9 | 13 | 50 |
| **R = + defer + eager** | 20 (989) | 13 (111) | 12 (715) | 13 (917) | **58** |

60 s:

| config | cluster | comm-ring | logistics | settlers | total |
|---|---|---|---|---|---|
| lazy-po ff (W1) | 20 | 5 | 12 | 5 | 42 |
| bfws2 skip + tiebreak sig (W3) | 20 | 10 | 18 | 6 | 54 |
| lazy-po ff + constfix | 20 (989) | 6 (25) | 12 (531) | 13 (910) | 51 |
| + penalty 100 | 20 (989) | 11 (86) | 14 (1059) | 13 (902) | 58 |
| **R** | 20 (989) | 15 (135) | 14 (1045) | 13 (917) | **62** |

Expansions with R: comm-ring 172 in total for 15 instances (neg-prod, unsolved by every earlier method: 15 expansions, 0.1 s; neg-mult-id 15173 -> 24; no-zero-prod 12 expansions, 42 s). Comm-ring plans are shorter than with bfws (12 vs 18-19).

## What got worse / did not work

- The penalty hurts quality on logistics p02: cost 12 -> 105 (it avoids buying a truck); the other commonly solved instances are equal or slightly cheaper. Penalty 10 and lazy-po add give 56 and 53 at 10 s.
- Eager without defer evaluates every creation everywhere: 50 at 10 s. Use both.
- Terms for all schemas with width 1 are very informative (zero-prod: the first preferred creation is the right one, 11 expansions) but one root evaluation takes 10 s with 6 objects and exceeds 40 s with 10; masking did not help. Not recommended as is.
- Settlers stays at 13 from 10 s to 60 s; logistics is below bfws+sig (14 vs 18).
- gbfs + ff + constfix: 5 on settlers at 10 s; preferred operators are essential.
- Relaxed-plan action instantiations (`extract_variable_instantiation_from_rule`) are garbled for some schemas, with or without rule collapsing, so FF miscounts some actions. Not fixed.
- `--param sym-validate=1` rejects valid plans on `dev/domains/object-creation-p2` (also with bfs/blind; `oc-validate.py` accepts them).

## Recommendation

`-s lazy-po -e ff --param p2-constfix=1 --param p2-create-penalty=100 --param p2-defer-create=1 --param p2-eager-create=1`: 62/75 at 60 s, no coverage loss in any domain against lazy-po ff. `p2-constfix` should become the default: it is a soundness fix for every Datalog heuristic.

Next: (1) a counter-aware relaxed plan for settlers (consumption counts per `(resource, place)` chain); (2) the fixed FF inside bfws with sig novelty, for the remaining plateaus in settlers and logistics; (3) repair the instantiation extraction.
