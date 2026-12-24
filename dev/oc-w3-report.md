# W3 report: novelty measures for created objects

All work is on `claude/object-creation-heuristics-ssv2lb`; `dev/run-tests.py` passes 202/202.

## Implemented

- New `src/search/novelty/object_creation_novelty.{h,cc}` (the header documents every knob). `ObjectCreationNovelty` maps a state to integer features (abstract atoms) and computes width-1/2 novelty per partition. Same call shape as `StandardNovelty` (state, #g, #r, optional added atoms for the effects-only check), so the R_x / alt / dq BFWS engines can adopt it. Hooked into `best_first_width_search.cc` only (bfws1/bfws2/iw1/iw2 + goalcount); active only with `--param nov-oc=...`.
- `nov-oc=skip | plain | class` (idea a, placeholder) `| rank` (idea c) `| sig`. `sig` replaces a created object by its signature: class + multiset of atoms it occurs in, so `in(p1,truck#7)` becomes `in(p1,<truck with at(_,l3)>)`. Always a full-state check.
- `nov-oc-class=type` (default; read off the `type@` atoms of the state, so it survives sym-canonical renaming) `| schema` (tracked in a trie of creation sequences; not with sym-canonical) `| none`.
- `nov-oc-count=N` (idea b: features (A,k), k<=N); `nov-oc-part=none|created|classes` + `nov-oc-part-cap` (idea d).
- `nov-oc-sig-atoms=single`: only atoms with exactly one created object feed signatures.
- `nov-oc-tiebreak=VARIANT` (+ `nov-oc-tiebreak-width`): second evaluator; the BFWS key becomes (primary novelty, secondary novelty, #g, g).
- Test entry `object-creation-novelty-01` in `dev/run-tests.py`, one README paragraph.

## Behaviour change (bug fix, object-creation tasks only)

`StandardNovelty` tested `e > original_number_objects` (off by one: the first created object has index n), and the effects-only path did not skip created atoms at all. Default bfws was therefore effectively "plain": `nov-oc=plain` reproduces the old baseline exactly (9/75). It now skips consistently. Default bfws1 9 -> 20, bfws2 10 -> 23 at 10s. Tasks without object creation are unaffected.

## Results: coverage (sum of plan costs), 10s, 4 jobs

| config | cluster | comm-ring | logistics | settlers | total |
|---|---|---|---|---|---|
| gbfs-gc (baseline best) | 4 (99) | 2 (5) | 6 (99) | 4 (56) | 16 |
| bfws1 old = plain = rank | 0 | 4 (14) | 0 | 5 (103) | 9 |
| bfws1 skip (= new default) | 4 (99) | 5 (20) | 6 (99) | 5 (103) | 20 |
| bfws1 class | 4 (99) | 5 (20) | 5 (72) | 5 (103) | 19 |
| bfws1 class count=2 | 4 (99) | 5 (20) | 5 (72) | 5 (103) | 19 |
| bfws1 class part=created | 4 (99) | 5 (20) | 6 (99) | 5 (103) | 20 |
| bfws1 sig | 19 (725) | 2 (5) | 16 (1429) | 5 (103) | 42 |
| bfws1 sig single | 19 (725) | 3 (9) | 16 (1429) | 5 (103) | 43 (41 on a rerun) |
| bfws1 sig part=created | 14 | 2 | 15 | 5 | 36 |
| bfws1 sig count=2 / class=schema | | | | | 40 / 40 |
| bfws2 skip (= new default) | 4 (99) | 9 (74) | 6 (99) | 5 (103) | 24 |
| bfws2 class | 5 (121) | 7 (37) | 5 (73) | 6 (194) | 23 |
| bfws2 class count=2 | 5 | 6 | 5 | 6 | 22 |
| bfws2 sig | 15 (443) | 2 (5) | 16 (1429) | 5 (103) | 38 |
| iw1 sig / iw2 class | | | | | 10 / 10 |
| **bfws2 skip + tiebreak sig** | 17 (586) | 9 (74) | 15 (1043) | 6 (158) | **47** |
| bfws2 class + tiebreak sig | 17 (583) | 6 (26) | 11 (356) | 10 (534) | 44 |
| bfws1 sig + tiebreak skip (w2) | 18 | 4 | 16 | 5 | 43 |
| bfws1 skip + tiebreak sig | 17 | 4 | 16 | 5 | 42 |
| bfws2 sig + tiebreak skip (w2) | 17 | 4 | 15 | 5 | 41 |
| bfws1 sig single + sym-canonical | 17 | 3 | 16 | 5 | 41 |
| bfws2 class + sym-canonical | 5 | 7 | 6 | 6 | 24 |

Tie-break rows use `nov-oc-sig-atoms=single`. Two cluster instances sit at the 10s limit, so sig rows vary by +-2 between runs.

## Results: 60s

| config | cluster | comm-ring | logistics | settlers | total |
|---|---|---|---|---|---|
| gbfs-gc | 4 (99) | 2 (5) | 6 (99) | 4 (56) | 16 |
| bfws2 (new default) | 4 (99) | 10 (91) | 6 (99) | 6 (146) | 26 |
| bfws1 class | 7 (159) | 5 (20) | 6 (99) | 5 (103) | 23 |
| bfws1 sig single | 20 (807) | 4 (14) | 19 (2659) | 5 (103) | 48 |
| **bfws2 skip + tiebreak sig** | 20 (807) | 10 (91) | 18 (2431) | 6 (158) | **54** |

Expansions (cost/expanded, 10s): logistics p08 gbfs 23/66428 -> sig 23/82; p10 27/129350 -> 27/64; cluster p02 25/11546 -> 25/184; p03 40/41569 -> 40/1230. Costs on commonly solved instances equal gbfs/bfs except logistics p09 (16 vs 15). On large logistics instances sig plans are long (p12 353, p14 386): quality there is poor.

## Validity

Novelty only orders and prunes; state generation and duplicate detection are untouched. All 377 plans of the final 10s and 60s runs were replayed (`sym-validate=1` and `oc-bench.py --validate`): 0 invalid.

## What worked

- `sig` is the win: it gives width-1 novelty the join "package p is in a truck at l" that goalcount lacks. Cluster 4 -> 20, logistics 6 -> 19 at 60s.
- `skip` at width 2 is best on comm-ring (untyped, everything is created; any abstraction that makes creations novel floods the queue). skip (w2) as primary with sig as tie-breaker keeps both: 54/75 at 60s against 16 for the baseline.

## What did not

- Placeholder (a), counting (b) and rank (c) alone give nothing over skip. rank == plain == the old behaviour is the worst: every creation is novel. Partitioning by #created (d) is neutral with class and harmful with sig (42 -> 36).
- IW prunes too much (10/75); with rank/plain it does not terminate.
- Settlers barely moves (5-6) except bfws2 class + tiebreak sig (10 at 10s; not run at 60s). Comm-ring is capped at 10.
- Bug hit and fixed: the tie-break evaluator segfaulted with tracked classes, and my first tie-break numbers were wrong because crashes counted as unsolved. Every tie-break number above is from the fixed build. `oc-bench.py` does not flag exit code -11; worth adding.

Not done: 60s run of bfws2 class + sig; wiring into alt/dq/rx engines (interface is ready); `main.cc` whitelist unchanged (not needed).

## Combine with

- W1 delete-relaxation heuristic as the BFWS heuristic / R_x counter over sig features: goalcount is now the weak part (settlers, plan quality in logistics).
- W2 sym-canonical: composes, plans validate, no coverage change at 10s (sig is already renaming-invariant); may help memory at 60s (4 of 21 unsolved were memory-outs).
- Suggested default for object-creation tasks: `bfws2 --param nov-oc=skip --param nov-oc-tiebreak=sig --param nov-oc-sig-atoms=single`, in a portfolio with `bfws2 nov-oc=class nov-oc-tiebreak=sig` for settlers.
