# P1 report: delete-relaxation heuristics + created-object novelty in the BFWS family

`dev/oc-bench.py --validate`, yannakakis, 4 jobs / 4 cores. `N` = `--param nov-oc=skip --param nov-oc-tiebreak=sig --param nov-oc-sig-atoms=single`. All 3675 runs: 0 crashes, 0 memory-outs, 0 invalid plans (every unsolved run is a timeout). `dev/run-tests.py`: 77 pass, the other 134 fail only on "plan was not validated" (no VAL here), as before.

## Built
- `novelty/atom_counter.h`: useful atoms with Skolem constants are *patterns*; a pattern is achieved if a state tuple instantiates it with created objects in the Skolem positions (same constant = same object). `p1-rx-joint=1`: all patterns of one Skolem constant need a single witness object.
- `dq-bfws{1,2}-rx`, `alt-bfws{1,2}` (and `bfws{1,2}-rx`): nov-oc novelty via `novelty/oc_novelty_tracker.h`, Skolem-aware R_x counter, preferred creating operators (`Skolem::achieves_useful_atom`) and dead-end pruning in alt-bfws. dq-bfws keeps the relaxed plan of the initial state, so a creating operator would be preferred forever (it bought trucks until timeout on logistics p01); there a successor is preferred iff it lowers #r. All whitelisted in `main.cc`.
- `bfws1/bfws2` with the `-e` heuristic (`best_first_width_search.h`): `p1-key=w,gc,h,p,r,g` (default `w,gc,g`), `p1-part=gc|h|gc+h` (novelty partition), `p1-h-eval=lazy|eager`, `p1-h-max-w=K` (evaluate only states of novelty <= K), `p1-dq=1` (boosted preferred queue).
- `-s p1-portfolio` (`search_engines/portfolio_search.{h,cc}`): sequential portfolio in one process; `p1-time=T` (CPU budget), `p1-portfolio=NAME:SHARE,...`.
- `dev/oc-bench.py`: outcome per run (solved/timeout/memory/exhausted/crash), `CRASH:` lines, outcome table. Three new `dev/run-tests.py` entries.

## Coverage (sum of plan costs)

| 10s | cluster | comm-ring | logistics | settlers | total |
|---|---|---|---|---|---|
| lazy-po + ff (ref) | 20 (989) | 5 (19) | 11 (422) | 5 (101) | 41 |
| bfws2 gc N (ref) | 15 (446) | 9 (74) | 16 (1429) | 6 (158) | 46 |
| bfws2 ff N key=w,h,g / key=w,p,h,g | | | | | 39 / 44 |
| bfws2 ff N key=w,h,g dq (`b2-dq`) | 20 (950) | 7 (33) | 13 (751) | 5 (101) | 45 |
| b2-dq part=gc+h / h-max-w=1 / add; eager h | | | | | 44 / 44 / 46; 32 |
| bfws1-rx / bfws2-rx / bfws2-rx rx-joint (N) | | | | | 35 / 40 / 42 |
| dq-bfws1-rx / dq-bfws2-rx; alt-bfws1 / alt-bfws2 (ff, N) | | | | | 34 / 39; 43 / 45 |
| alt-bfws2 add N | 20 (843) | 9 (58) | 13 (654) | 5 (101) | 47 |
| bfws2 gc class+sig | 18 | 6 | 11 | 9 | 44 |
| pf: b2-dq 0.3 -> bfws2-sig | 20 (950) | 9 (70) | 15 (1115) | 6 (158) | 50 |
| pf: alt-bfws2-add 0.3 -> bfws2-sig; pf3: alt2-add 0.2, sig 0.5, class-sig | | | | | 49; 47 |
| pfA: bfws2-sig 0.75 -> class-sig | 16 | 9 | 15 | 6 | 46 |
| pfB: alt2-add 0.1, sig 0.65, class-sig | 17 | 9 | 15 | 6 | 47 |

| 60s | cluster | comm-ring | logistics | settlers | total |
|---|---|---|---|---|---|
| lazy-po + ff (ref) | 20 (989) | 5 (19) | 13 (698) | 5 (101) | 43 |
| bfws2 gc N (ref) | 20 (807) | 10 (91) | 18 (2431) | 6 (158) | 54 |
| b2-dq (ff); alt-bfws2 ff N: 48 | 20 (950) | 9 (58) | 15 (1300) | 5 (101) | 49 |
| alt-bfws2 add N | 20 (843) | 9 (58) | 15 (1127) | 5 (101) | 49 |
| bfws2 gc class+sig | 20 (844) | 8 (56) | 12 (445) | 12 (767) | 52 |
| pf: alt2-add 0.3 -> bfws2-sig | 20 (843) | 10 (75) | 16 (1467) | 6 (148) | 52 |
| pf3 | 20 (843) | 9 (58) | 16 (1467) | 12 (763) | 57 |
| pfB | 20 (841) | 9 (70) | 18 (2469) | 11 (672) | 58 |
| **pfA** (`-s p1-portfolio` default) | 20 (807) | 10 (91) | 18 (2431) | 11 (682) | **59** |

`sym-canonical=1` at 60s on bfws2 N, alt-bfws2 add, pf(alt2-add), pf3: identical coverage (54 / 49 / 52 / 57), costs within 2%, no memory-outs with or without. At 10s: 46 -> 47, 47 -> 45, 49 -> 49, 47 -> 49 (noise on cluster). Neutral.

## Plan cost and expansions (60s, the 43 instances lazy-po+ff solves; all rows solve them)

| config | cost | logistics cost (13) | expansions |
|---|---|---|---|
| lazy-po + ff | 1807 | 698 | 58244 |
| bfws2 gc N | 1452 | 513 | 314026 |
| alt-bfws2 ff N | 1591 | 576 | 15172 |
| alt-bfws2 add N | 1519 | 555 | 22236 |
| b2-dq | 1764 | 693 | 13940 |
| pf3 (last component only) | 1508 | 544 | 24429 |

## What worked
- Portfolios: components are complementary. bfws2-sig solves 50 of its 54 within 12s and class-sig adds 5-6 settlers instances, so pfA gets 59/75 at 60s (+5 over the best single config). At 10s a short heuristic slice first is better (50), because alt-bfws/b2-dq solve all 20 cluster instances in under 6s.
- alt-bfws2 + add + N is the best single heuristic-informed BFWS (47 at 10s, above both references) with 14x fewer expansions than bfws2 gc.
- Preferred operators over created objects (dq / `p`) make h useful inside bfws: cluster 15 -> 20.

## What did not
- Plan quality: on commonly solved instances the bfws2 gc plans are already the cheapest (1452 vs 1807 for lazy-po+ff; logistics 513 vs 698); adding h to the key made them longer, not shorter. The long logistics plans (p13 720, p14 386, p16 282) are on instances no heuristic config solves, so I could not improve them.
- The heuristics are too slow to carry bfws on large tasks: 10-20 ms per FF evaluation on big logistics instances (p11: 229 expansions in 4s) vs thousands of expansions/s with goalcount. Every h variant loses logistics (12-15 vs 16-18); eager evaluation is the worst (32); sparse evaluation, h in the partition and Skolem depth 0 did not help.
- R_x: #r adds novelty partitions and weakens pruning: bfws2-rx 40 < 46; the joint witness recovers 2.

## Caveats
- Portfolio shares were chosen from solve times on these same 75 instances (no per-instance tuning, but fitted to this set). pfA / pfB / pf3 are within noise; pfA at 10s equals bfws2 gc N (46).
- `p1-time` must match the external limit (default 60).

## Recommended default
`-s p1-portfolio -e ff --param p1-time=<limit>` (= `bfws2-sig:0.75,bfws2-class-sig:1`); around 10s `--param p1-portfolio=bfws2-ff-dq:0.3,bfws2-sig:1`. Best single engine: `bfws2 -e goalcount N` (60s) or `alt-bfws2 -e add N` (10s, fewer expansions).
