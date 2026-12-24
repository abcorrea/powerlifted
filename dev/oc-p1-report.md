# P1 report: delete-relaxation heuristics + created-object novelty in the BFWS family

`oc-bench.py --validate`, yannakakis, 4 jobs. `N` = `--param nov-oc=skip --param nov-oc-tiebreak=sig --param nov-oc-sig-atoms=single`. All 4515 runs: 0 crashes, 0 memory-outs, 0 invalid plans. `dev/run-tests.py`: 85 pass; the other 134 only lack VAL ("plan was not validated"), as before.

## Built
- `novelty/atom_counter.h`: useful atoms with Skolem constants are *patterns*; a pattern is achieved if a state tuple instantiates it with created objects in the Skolem positions (same constant = same object). `p1-rx-joint=1`: all patterns of one Skolem constant need a single witness object.
- `dq-bfws{1,2}-rx`, `alt-bfws{1,2}` (and `bfws{1,2}-rx`): nov-oc novelty via `novelty/oc_novelty_tracker.h`, Skolem-aware R_x counter, preferred creating operators (`Skolem::achieves_useful_atom`) and dead-end pruning in alt-bfws. dq-bfws keeps the initial relaxed plan, so a creating operator would be preferred forever (endless truck buying on logistics p01); there a successor is preferred iff it lowers #r. All whitelisted in `main.cc`.
- `bfws1/bfws2` with the `-e` heuristic (`best_first_width_search.h`): `p1-key=w,gc,h,p,r,g` (default `w,gc,g`), `p1-part=gc|h|gc+h` (novelty partition), `p1-h-eval=lazy|eager`, `p1-h-max-w=K` (evaluate only states of novelty <= K), `p1-dq=1` (boosted preferred queue).
- `-s p1-portfolio` (`search_engines/portfolio_search.{h,cc}`): sequential portfolio in one process; `p1-time=T` (CPU budget), `p1-portfolio=NAME:SHARE,...`.
- `dev/oc-bench.py`: outcome per run, `CRASH:` lines, outcome table. Three new `dev/run-tests.py` entries.

## Coverage (sum of plan costs)

| 10s | cluster | comm-ring | logistics | settlers | total |
|---|---|---|---|---|---|
| lazy-po + ff (ref) | 20 (989) | 5 (19) | 11 (422) | 5 (101) | 41 |
| bfws2 gc N (ref) | 15 (446) | 9 (74) | 16 (1429) | 6 (158) | 46 |
| bfws2 ff N key=w,h,g dq (`b2-dq`) | 20 (950) | 7 (33) | 13 (751) | 5 (101) | 45 |
| b2-dq part=gc+h / h-max-w=1 / add; no dq key=w,h,g / w,p,h,g / eager | | | | | 44 / 44 / 46; 39 / 44 / 32 |
| bfws1-rx / bfws2-rx / bfws2-rx rx-joint (N) | | | | | 35 / 40 / 42 |
| dq-bfws1-rx / dq-bfws2-rx; alt-bfws1 / alt-bfws2 (ff, N) | | | | | 34 / 39; 43 / 45 |
| alt-bfws2 add N | 20 (843) | 9 (58) | 13 (654) | 5 (101) | 47 |
| pf: b2-dq 0.3 -> bfws2-sig | 20 (950) | 9 (70) | 15 (1115) | 6 (158) | 50 |
| pf alt2-add 0.3 -> sig; pf3 (alt2-add 0.2, sig 0.5, class-sig) | | | | | 49; 47 |
| pfA: bfws2-sig 0.75 -> class-sig | 16 | 9 | 15 | 6 | 46 |
| pfB: alt2-add 0.1, sig 0.65, class-sig (default) | 17 | 9 | 15 | 6 | 47 |

| 60s | cluster | comm-ring | logistics | settlers | total |
|---|---|---|---|---|---|
| lazy-po + ff (ref) | 20 (989) | 5 (19) | 13 (698) | 5 (101) | 43 |
| bfws2 gc N (ref) | 20 (807) | 10 (91) | 18 (2431) | 6 (158) | 54 |
| b2-dq (ff); alt-bfws2 ff N: 48 | 20 (950) | 9 (58) | 15 (1300) | 5 (101) | 49 |
| alt-bfws2 add N | 20 (843) | 9 (58) | 15 (1127) | 5 (101) | 49 |
| bfws2 gc class+sig | 20 (844) | 8 (56) | 12 (445) | 12 (767) | 52 |
| pf3 (pf alt2-add 0.3 -> sig: 52) | 20 (843) | 9 (58) | 16 (1467) | 12 (763) | 57 |
| pfB (`-s p1-portfolio` default) | 20 (841) | 9 (70) | 18 (2469) | 11 (672) | 58 |
| **pfA** | 20 (807) | 10 (91) | 18 (2431) | 11 (682) | **59** |

`sym-canonical=1` on bfws2 N, alt-bfws2 add, pf(alt2-add), pf3: identical coverage at 60s (54 / 49 / 52 / 57), costs within 2%, no memory-outs either way; +-2 at 10s. Neutral.

## Second set: `dev/oc-domains` (60 instances, `sym-validate=1`, all plans replayed OK)

| 10s / 60s | cutting-stock | graph-col. | relay | staffing | total |
|---|---|---|---|---|---|
| lazy-po + ff | 2 / 2 | 4 / 6 | 15 / 15 | 4 / 5 | 25 / 28 |
| bfws2 gc N | 15 / 15 | 4 / 6 | 9 / 11 | 5 / 5 | 33 / 37 |
| alt-bfws2 add N | 14 / 15 | 4 / 6 | 15 / 15 | 4 / 5 | 37 / 41 |
| pfA | 15 / 15 | 4 / 6 | 9 / 10 | 4 / 5 | 32 / 36 |
| pfB (default) | 15 / 15 | 4 / 6 | 14 / 15 | 5 / 5 | 38 / 41 |

The heuristic matters here (relay-network): pfA, with no heuristic component, is the worst portfolio. pfB is near the top on both sets (47 / 58 and 38 / 41), hence the default.

## Plan cost / logistics cost / expansions (60s, the 43 instances lazy-po+ff solves)
lazy-po+ff 1807 / 698 / 58244; bfws2 gc N 1452 / 513 / 314026; alt-bfws2 ff N 1591 / 576 / 15172; alt-bfws2 add N 1519 / 555 / 22236; b2-dq 1764 / 693 / 13940.

## What worked
- Portfolios: components are complementary. bfws2-sig solves 50 of its 54 within 12s and class-sig adds 5-6 settlers instances, so pfA / pfB get 59 / 58 of 75 at 60s (+4-5 over the best single config). At 10s a heuristic slice first is better (50): alt-bfws/b2-dq solve all of cluster in under 6s.
- alt-bfws2 + add + N is the best single heuristic BFWS (47 at 10s, above both references), 14x fewer expansions than bfws2 gc.
- Preferred operators over created objects make h useful inside bfws: cluster 15 -> 20.

## What did not
- Plan quality: on commonly solved instances the bfws2 gc plans are already the cheapest (1452 vs 1807 for lazy-po+ff; logistics 513 vs 698); adding h to the key made them longer, not shorter. The long plans (logistics p13 720, p14 386) are on instances no heuristic config solves.
- The heuristics are too slow to carry bfws on large tasks: 10-20 ms per FF evaluation on big logistics instances (p11: 229 expansions in 4s) vs thousands of expansions/s with goalcount. Every h variant loses logistics (12-15 vs 16-18); eager, sparse evaluation, h in the partition and Skolem depth 0 did not help.
- R_x: #r adds novelty partitions and weakens pruning (bfws2-rx 40 < 46; joint witness +2).

## Caveats
- Portfolio shares were fitted to solve times on the first 75 instances. On the first set pfA / pfB / pf3 are within noise.
- `p1-time` must match the external limit.

## Recommended default
`-s p1-portfolio -e ff --param p1-time=<limit>` (= pfB, `alt-bfws2-add:0.1,bfws2-sig:0.65,bfws2-class-sig:1`). Best single engine: `alt-bfws2 -e add N`.
