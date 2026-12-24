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

`baseline-10s.txt` has a first 10-second table. Do not pass `--validate`
for graph-coloring, relay-network and staffing yet: `dev/oc-validate.py`
does not support axioms (quantified preconditions are compiled into
axioms) and reports every plan as invalid. Use the planner's own replay
check instead (`--param sym-validate=1`).
