#! /usr/bin/env python3
"""Validate a plan of a task with object creation against the translated task.

Usage: dev/oc-validate.py TASK.lifted PLAN_FILE

VAL does not understand ':new' effects, so this is an independent (and
deliberately naive) re-implementation of the semantics on the translator
output: it replays the plan from the initial state, checks every
precondition, applies the effects (deletes first), numbers created objects
consecutively and finally checks the goal. Schemas that share a name (split
disjunctions) and parameters that are not printed in the plan are resolved by
backtracking. Exit code 0 iff the plan is valid; prints the plan cost.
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

    t = {}
    for _ in range(section("TYPES")):
        nxt(), nxt()
    preds = []
    for _ in range(section("PREDICATES")):
        name, _, arity = nxt(), nxt(), int(nxt())
        nxt(), nxt()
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
        atoms = []
        for _ in range(nprec + neff):
            pname, pred, neg, n = nxt(), int(nxt()), nxt() == "1", int(nxt())
            atoms.append((pname, pred, neg, [(nxt(), int(nxt())) for _ in range(n)]))
        schemas.append(dict(name=name, cost=cost, nargs=nargs, next=next_, fresh=fresh,
                            prec=atoms[:nprec], eff=atoms[nprec:]))
    assert nxt() == "AXIOMS" and nxt() == "0", "axioms are not supported"
    return preds, objects, init, goal, schemas


def ground(args, inst, new):
    return tuple(i if k == "c" else inst[i] if k == "p" else new[i] for k, i in args)


def applicable(s, state, inst):
    for pname, pred, neg, args in s["prec"]:
        g = ground(args, inst, {})
        holds = (g[0] == g[1]) if pname == "=" else ((pred,) + g) in state
        if holds == neg:
            return False
    return True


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
    preds, objects, init, goal, schemas = parse(sys.argv[1])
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
        if i == len(steps):
            return all((atom in state) != neg for neg, atom in goal)
        name, args, created = steps[i]
        if any(a >= num_objects for a in args):
            return False
        for s in schemas:
            if s["name"] != name or s["next"] != len(args) or len(s["fresh"]) != len(created):
                continue
            hidden = s["nargs"] - s["next"]
            for extra in itertools.product(range(num_objects), repeat=hidden):
                inst = args + list(extra)
                if not applicable(s, state, inst):
                    continue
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
