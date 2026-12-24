#! /usr/bin/env python3
"""Validate a plan of a task with object creation against the translated task.

Usage: dev/oc-validate.py TASK.lifted PLAN_FILE

VAL does not understand ':new' effects, so this is an independent (and
deliberately naive) re-implementation of the semantics on the translator
output: it replays the plan from the initial state, checks every
precondition, applies the effects (deletes first), numbers created objects
consecutively and finally checks the goal. Schemas that share a name (split
disjunctions) and parameters that are not printed in the plan (compiled-away
existential quantifiers) are resolved by backtracking.

Supported fragment (everything the planner accepts): negated preconditions
and goals, (in)equalities, and axioms. Derived atoms are never stored: before
every precondition check and before the goal check the derived predicates are
recomputed from the fluent and static atoms by a naive fixpoint, stratum by
stratum; a negated body atom is negation as failure, which is well defined
because it refers to a fluent, a static or a strictly lower stratum (asserted).
Variables that no positive atom binds range over all objects that exist in
the state (original and created).

Exit code 0 iff the plan is valid; prints the plan cost.
"""

import itertools
import re
import sys


def parse(path):
    tok = open(path).read().split("\n", 2)[2].split()
    pos = [0]

    def nxt():
        pos[0] += 1
        return tok[pos[0] - 1]

    def section(name):
        assert nxt() == name, name
        return int(nxt())

    def literals(n):
        lits = []
        for _ in range(n):
            pname, pred, neg, k = nxt(), int(nxt()), nxt() == "1", int(nxt())
            lits.append((pname, pred, neg, [(nxt(), int(nxt())) for _ in range(k)]))
        return lits

    for _ in range(section("TYPES")):
        nxt(), nxt()
    preds, derived = [], set()
    for i in range(section("PREDICATES")):
        name, idx, arity = nxt(), int(nxt()), int(nxt())
        assert idx == i
        nxt()
        if nxt() == "1":
            derived.add(idx)
        for _ in range(arity):
            nxt()
        preds.append(name)
    objects = []
    for _ in range(section("OBJECTS")):
        objects.append(nxt())
        nxt()
        for _ in range(int(nxt())):
            nxt()
    init = set()
    for _ in range(section("INITIAL-STATE")):
        nxt(), nxt()
        pred, neg, n = int(nxt()), nxt(), int(nxt())
        assert neg == "0" and pred not in derived
        init.add((pred,) + tuple(int(nxt()) for _ in range(n)))
    goal = []
    for _ in range(section("GOAL")):
        nxt()
        pred, neg, n = int(nxt()), nxt() == "1", int(nxt())
        goal.append((neg, (pred,) + tuple(int(nxt()) for _ in range(n))))
    schemas = []
    for _ in range(section("ACTION-SCHEMAS")):
        name, cost, nargs, next_, nfresh, nprec, neff = (
            nxt(), int(nxt()), int(nxt()), int(nxt()), int(nxt()), int(nxt()), int(nxt()))
        for _ in range(nargs):
            nxt(), nxt(), nxt()
        fresh = []
        for _ in range(nfresh):
            fresh.append((nxt(), int(nxt())))
            nxt()
        prec, eff = literals(nprec), literals(neff)
        assert all(e[1] not in derived for e in eff)
        schemas.append(dict(name=name, cost=cost, nargs=nargs, next=next_, fresh=fresh,
                            prec=prec, eff=eff))
    assert nxt() == "AXIOMS"
    naxioms, nstrata = int(nxt()), int(nxt())
    axioms = []
    for _ in range(naxioms):
        nxt()
        head, stratum, nhead, nexist, nbody = (
            int(nxt()), int(nxt()), int(nxt()), int(nxt()), int(nxt()))
        for _ in range(nhead + nexist):
            nxt(), nxt(), nxt()
        assert head in derived
        axioms.append(dict(head=head, stratum=stratum, nhead=nhead,
                           nvars=nhead + nexist, body=literals(nbody)))
    assert pos[0] == len(tok)
    # Stratification: all axioms of a predicate share its stratum; a positive
    # derived body atom is at most as high as the head, a negated one lower.
    stratum = {}
    for ax in axioms:
        assert 0 <= ax["stratum"] < nstrata
        assert stratum.setdefault(ax["head"], ax["stratum"]) == ax["stratum"]
    for ax in axioms:
        for _, pred, neg, _ in ax["body"]:
            if pred in derived:
                assert pred in stratum and stratum[pred] <= ax["stratum"] - int(neg)
    return preds, objects, init, goal, schemas, axioms, nstrata


def ground(args, inst, new):
    return tuple(i if k == "c" else inst[i] if k == "p" else new[i] for k, i in args)


def instantiations(lits, atoms, inst, num_objects):
    """All completions of the partial instantiation `inst` (a list with None
    for unbound parameters) over the existing objects that satisfy the
    conjunction of literals `lits` in the set of atoms `atoms`."""
    def unify(args, tup, cur):
        cur = list(cur)
        for (k, i), o in zip(args, tup):
            if k == "c":
                if i != o:
                    return None
            elif cur[i] is None:
                cur[i] = o
            elif cur[i] != o:
                return None
        return cur

    positive = [(pred, args) for pname, pred, neg, args in lits if not neg and pname != "="]

    def holds(cur):
        for pname, pred, neg, args in lits:
            g = ground(args, cur, {})
            h = (g[0] == g[1]) if pname == "=" else ((pred,) + g) in atoms
            if h == neg:
                return False
        return True

    def rec(j, cur):
        if j < len(positive):
            pred, args = positive[j]
            for atom in atoms:
                if atom[0] == pred and len(atom) == len(args) + 1:
                    nxt = unify(args, atom[1:], cur)
                    if nxt is not None:
                        yield from rec(j + 1, nxt)
            return
        free = [i for i, v in enumerate(cur) if v is None]
        for objs in itertools.product(range(num_objects), repeat=len(free)):
            full = list(cur)
            for i, o in zip(free, objs):
                full[i] = o
            if holds(full):
                yield full

    yield from rec(0, list(inst))


def extend(state, axioms, nstrata, num_objects):
    """The state plus all derived atoms (naive stratified fixpoint)."""
    atoms = set(state)
    for stratum in range(nstrata):
        changed = True
        while changed:
            changed = False
            new = set()
            for ax in axioms:
                if ax["stratum"] != stratum:
                    continue
                for inst in instantiations(ax["body"], atoms, [None] * ax["nvars"], num_objects):
                    head = (ax["head"],) + tuple(inst[:ax["nhead"]])
                    if head not in atoms:
                        new.add(head)
            if new:
                atoms |= new
                changed = True
    return atoms


def apply(s, state, inst, num_objects):
    new = {idx: num_objects + k for k, (_, idx) in enumerate(s["fresh"])}
    succ = set(state)
    for neg_pass in (True, False):
        for pname, pred, neg, args in s["eff"]:
            if neg != neg_pass:
                continue
            atom = (pred,) + ground(args, inst, new)
            if neg:
                succ.discard(atom)
            else:
                succ.add(atom)
    return succ, new


def main():
    preds, objects, init, goal, schemas, axioms, nstrata = parse(sys.argv[1])
    index = {o: i for i, o in enumerate(objects)}
    steps = []
    for line in open(sys.argv[2]):
        m = re.match(r"\d+: \(([^)]*)\) ;\[created objects: (.*)\]", line)
        if not m:
            continue
        words = m.group(1).split()
        created = [int(x) for x in re.findall(r"@NEW-OBJ-(\d+),", m.group(2))]
        args = [int(w[9:]) if w.startswith("@NEW-OBJ-") else index[w] for w in words[1:]]
        steps.append((words[0], args, created))

    sys.setrecursionlimit(100000)

    def replay(i, state, num_objects):
        full = extend(state, axioms, nstrata, num_objects) if axioms else state
        if i == len(steps):
            return all((atom in full) != neg for neg, atom in goal)
        name, args, created = steps[i]
        if any(a >= num_objects for a in args):
            return False
        for s in schemas:
            if s["name"] != name or s["next"] != len(args) or len(s["fresh"]) != len(created):
                continue
            partial = args + [None] * (s["nargs"] - s["next"])
            seen = set()
            for inst in instantiations(s["prec"], full, partial, num_objects):
                if tuple(inst) in seen:
                    continue
                seen.add(tuple(inst))
                succ, new = apply(s, state, inst, num_objects)
                if sorted(new.values()) != sorted(created):
                    continue
                if replay(i + 1, succ, num_objects + len(new)):
                    return True
        return False

    if replay(0, init, len(objects)):
        cost = 0
        for name, args, created in steps:
            cost += min(s["cost"] for s in schemas if s["name"] == name)
        print("Plan valid: %d steps, cost %d" % (len(steps), cost))
        return 0
    print("PLAN INVALID")
    return 1


if __name__ == "__main__":
    sys.exit(main())
