# W2 report: symmetry reduction over created objects (state canonicalization)

Pushed to `claude/object-creation-heuristics-ssv2lb` (merged with the Skolem-heuristics work; no behaviour change when the param is off).

## Implemented
- `src/search/symmetry/canonicalizer.{h,cc}` (new), hooked into `SparseStatePacker::pack` (`states/sparse_states.{h,cc}`), so every engine gets it. Enable with `--param sym-canonical=1`.
  - Colour refinement (1-WL) over created objects; original objects are fixed anchors. Created objects are renumbered by colour; indices are compacted (objects in no atom are dropped).
  - Remaining ties are broken by individualization-refinement (greedy by default).
  - Params: `sym-refine=0` (compaction only), `sym-ir=0` (ties stay in incoming order), `sym-trace=1` (invariant-pruned candidates), `sym-leaves=N` (explore N IR leaves, keep the smallest form; default 1), `sym-validate=0/1`.
- Plan extraction (`search_engines/search.cc`, `check_goal`): the plan found on canonical states is replayed from the initial state while tracking the renamings (`decanonicalize_plan`), giving a plan in the plain semantics (new object = next free index). No per-node memory.
- Replay check `validate_plan`: each step must be among the plain generator's applicable actions (same instantiation and created objects) and the end state must satisfy the goal; prints `Plan validation: OK`, else exit 32. On by default with sym-canonical; usable alone via `--param sym-validate=1`.
- `main.cc` prints `Symmetry: ...` statistics. `Task::has_object_creation` made const. Whitelists not changed (nothing new needed).
- `dev/sym-check.py`: all variants x {bfs, astar, gbfs, lazy, bfws1, iw1} on all 75 instances vs plain: validation, plan-file object numbering, equal bfs length / astar cost, registered <= plain.
- `dev/run-tests.py`: new domain `dev/domains/object-creation-symmetry` (pins 1145 -> 236 registered states, cost 9). `dev/oc-bench.py` also records registered / validated / symmetry stats.

## Correctness
- sym-check (2s limit): 2250 runs, 259 solved, 184 compared with plain, 0 errors.
- 60s benchmark with `--validate` (independent `dev/oc-validate.py`): 84/84 solved runs valid; every sym plan also passed the internal replay.
- `run-tests.py`: all cost/output checks pass; the 134 failures are only "plan was not validated" because VAL is not installed in my container.

## Results
yannakakis, 4 jobs on 4 cores, so times are noisy. Coverage, (c = cost sum).

| 10s | cluster | comm-ring | logistics | settlers | total |
|---|---|---|---|---|---|
| bfs | 1 (9) | 2 (5) | 2 (20) | 2 (20) | 7 |
| bfs-sym | 2 (28) | 2 (5) | 4 (48) | 2 (20) | 10 |
| gbfs-gc | 4 (99) | 2 (5) | 5 (72) | 4 (56) | 15 |
| gbfs-gc-sym | 4 (99) | 2 (5) | 6 (99) | 4 (56) | 16 |
| lazy-gc | 3 (59) | 1 (2) | 4 (49) | 4 (60) | 12 |
| lazy-gc-sym | 3 (59) | 1 (2) | 6 (99) | 4 (60) | 14 |

| 60s | cluster | comm-ring | logistics | settlers | total |
|---|---|---|---|---|---|
| bfs | 1 (9) | 2 (5) | 2 (20) | 3 (30) | 8 |
| bfs-sym | 2 (28) | 2 (5) | 4 (48) | 3 (30) | 11 |
| gbfs-gc | 4 (99) | 2 (5) | 6 (99) | 4 (56) | 16 |
| gbfs-gc-sym | 5 (124) | 2 (5) | 7 (133) | 4 (56) | 18 |
| lazy-gc | 4 (99) | 1 (2) | 6 (99) | 4 (60) | 15 |
| lazy-gc-sym | 4 (99) | 1 (2) | 7 (133) | 4 (60) | 16 |

No instance was lost by sym in any config; plan costs on commonly solved instances are identical.

Expansions, plain -> sym (60s run):
- logistics gbfs: p08 66428 -> 6220, p10 129350 -> 7623, p09 562 -> 302, p17 1482 -> 716; p03 newly solved (221837 exp, 43s).
- logistics lazy: p08 206326 -> 11497 (25s -> 1.2s), p10 297521 -> 12428 (36s -> 0.9s); p03 newly solved (58s, borderline).
- logistics bfs: p02 22562 -> 1798; p09, p17 newly solved.
- cluster: gbfs p02 11546 -> 11119, p03 41569 -> 41400, p10 25795 -> 25683 (about 1-4%); p06 newly solved by gbfs-sym (239345 exp, 44s); bfs-sym newly solves p02 with cost 19 (gbfs finds 25).
- comm-ring: bfs neg-prod-cancellation 7407 -> 6231; nothing new solved.
- settlers: identical expansions everywhere. The solved instances never create an object in the explored region, so there is nothing to reduce.

Registered states, bfs, both solved: logistics p02 72837 -> 3509, p01 133 -> 49; comm-ring neg-prod-cancellation 1256050 -> 599317; cluster p01 93 -> 51; settlers p02/p05/p07 unchanged. State spaces are infinite, so these are counts at goal time, not exhaustive runs.

## Overhead
About 0.6-0.8 microseconds per packed state, 8-9% of search time over solved sym runs. Visible as a slowdown only where there is no reduction (settlers p07 bfs 12.6s -> 22.2s and cluster p03 gbfs 4.1s -> 7.6s in the 60s run, both measured under full load; the 10s run showed 4.6s vs 4.6s for the latter).

## Ties and dead objects
- Ties after refinement are common (about 20% of states overall, 60% in logistics: idle twin trucks) but were always between automorphic objects: with `sym-trace=1 sym-leaves=50`, no run in sym-check saw two leaves with different canonical forms. Greedy IR is exact in practice here; even `sym-ir=0` gives the same counts on my test domain.
- Dead objects never occur (0 states in all runs): created objects keep their `type@` atoms forever, and comm-ring actions have unconstrained parameters. Compaction is implemented but inert. Dropping objects that only have type atoms would be unsound in general.

## What did not work / limits
- Gain is domain-specific: large on logistics (many interchangeable trucks), small on cluster (at most ~4 nodes that quickly differ) and comm-ring, zero on settlers.
- Only created objects are permuted. Symmetries among original objects (interchangeable packages/files) are untouched; that needs task automorphisms respecting statics and goal.
- Heuristics and novelty are evaluated on the pre-canonical successor (canonical parent, new objects appended); novelty tables untouched. bfws1 does not solve my small test task in 10s with or without sym, so it is not in the regression test.
- Pre-existing, not changed: GBFS/lazy reopen a node without updating its parent (plans stay valid, g bookkeeping may be off).

## Combine with
- Orthogonal to heuristics and search algorithms; it only removes duplicates. I would turn it on by default for object-creation tasks together with the delete-relaxation heuristics and any creation-aware search, since those reach states with more created objects, where the reduction grows.
- Novelty search: computing novelty on canonical ids (unpack after pack) would make created-object atoms comparable across branches; cheap to try.
- `--param sym-validate=1` is a free plan check for every worker's config.
