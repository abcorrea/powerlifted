# More object-creation domains

Four domains that combine object creation with PDDL fragments the original
[object-creation benchmarks](https://github.com/abcorrea/object-creation-benchmarks)
do not use. Each has `domain.pddl` and `p01`..`p15` (increasing size);
`generate.py` produced them (`generate.py --all` rewrites them, and
`generate.py DOMAIN --seed N [--option value ...]` prints a new instance).
All instances are solvable by construction.

| Domain | Fragment on top of object creation | What it stresses |
|---|---|---|
| `cutting-stock` | inequality; several objects created by one action; created objects consumed again | dead objects, creation from created objects to unbounded depth, an infinite state space even modulo renaming |
| `graph-coloring` | universally quantified preconditions with negation; quantified goal | a parameterless, always applicable creating action; fully interchangeable created objects; a constraint the delete relaxation cannot see |
| `relay-network` | recursive derived predicates, negated preconditions, inequality | goal atoms derived through created objects (transitive closure over created relays) |
| `staffing` | disjunctive and universally quantified preconditions, negation | two creating actions of different cost for the same type; trade-off between creating and reusing |

Run them with the benchmark runner:

```bash
dev/oc-bench.py --benchmarks dev/oc-domains \
    --domains cutting-stock,graph-coloring,relay-network,staffing \
    --time 10 --config lazy-po-ff:lazy-po:ff
```

`baseline-10s.txt` has a first 10-second table. `--validate` replays every
plan with `dev/oc-validate.py`, which supports the whole fragment (axioms
with recursion and stratified negation, negated preconditions and goals,
(in)equalities, parameters that are not printed in the plan).

Useful switches for these domains (see `dev/oc-p3-report.md`):

- `--param p3-gc=1` (implies `sym-canonical=1`): sound garbage collection of
  dead created objects (`src/search/symmetry/garbage.h`); needed by lazy
  search on `cutting-stock`.
- `--param p3-alt=1`: fair alternation of the two open lists of `lazy-po`.
- translator option `--expand-goal-quantifiers` (runner:
  `--translate-args=--expand-goal-quantifiers`): the quantified goals of
  `graph-coloring` and `staffing` become one atom per vertex / task instead
  of a single derived atom that makes every heuristic blind.
