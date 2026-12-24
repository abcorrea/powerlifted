#! /usr/bin/env python3
"""Compile monotone actions into derived predicates (domain independent).

Usage: dev/oc-monotone-compile.py DOMAIN PROBLEM OUT_DOMAIN OUT_PROBLEM [--info FILE]
           [--monotone-only]

An action schema is *monotone* if it creates no objects, has no delete,
conditional or quantified effects, its precondition is a conjunction of
positive atoms (and equalities), and no predicate it adds is ever deleted or
occurs negated anywhere in the task. Applying a monotone action can never
disable anything, so the facts reachable through monotone actions alone are a
Datalog closure of the state. This script moves that closure out of the
search space: every predicate P added by a monotone action is split into a
base predicate P--base (initial state, effects of the other actions) and the
derived predicate P, with one axiom per (monotone action, add effect). The
monotone actions disappear, so search only branches over the remaining
actions (in theorem-proving style tasks: the object creations).

A plan of the compiled task lacks the monotone steps; dev/oc-monotone-plan.py
re-inserts them and validates the result against the original task. Tasks
without monotone actions are written back unchanged (apart from formatting).
"""

import json
import re
import sys


def tokenize(text):
    text = re.sub(r";[^\n]*", "", text).lower()
    return re.findall(r"\(|\)|[^\s()]+", text)


def parse(tokens):
    stack = [[]]
    for t in tokens:
        if t == "(":
            stack.append([])
        elif t == ")":
            top = stack.pop()
            stack[-1].append(top)
        else:
            stack[-1].append(t)
    assert len(stack) == 1, "unbalanced parentheses"
    return stack[0][0]


def dump(e, indent=0):
    if isinstance(e, str):
        return e
    flat = "(" + " ".join(dump(x) for x in e) + ")"
    if len(flat) <= 100 or indent > 6:
        return flat
    pad = "\n" + "  " * (indent + 1)
    return "(" + dump(e[0]) + "".join(pad + dump(x, indent + 1) for x in e[1:]) + ")"


def typed_list(lst):
    """[(name, type)] of a PDDL typed list."""
    out, pending, i = [], [], 0
    while i < len(lst):
        if lst[i] == "-":
            out += [(n, lst[i + 1]) for n in pending]
            pending = []
            i += 2
        else:
            pending.append(lst[i])
            i += 1
    return out + [(n, "object") for n in pending]


def untyped(pairs):
    out = []
    for n, t in pairs:
        out += [n, "-", t]
    return out


def conjuncts(f):
    if f == [] or f is None:
        return []
    if f[0] == "and":
        return [c for x in f[1:] for c in conjuncts(x)]
    return [f]


class Action:
    def __init__(self, sexp):
        self.sexp = sexp
        self.name = sexp[1]
        self.fields = {sexp[i]: sexp[i + 1] for i in range(2, len(sexp) - 1, 2)}
        self.params = typed_list(self.fields.get(":parameters", []))
        self.pre = self.fields.get(":precondition", [])
        self.eff = self.fields.get(":effect", [])


def literals(f, positive=True, out=None):
    """(positive?, atom) for every atom of a formula or effect."""
    out = [] if out is None else out
    if not f or isinstance(f, str):
        return out
    head = f[0]
    if head in ("and", "or"):
        for x in f[1:]:
            literals(x, positive, out)
    elif head == "not":
        literals(f[1], not positive, out)
    elif head == "imply":
        literals(f[1], not positive, out)
        literals(f[2], positive, out)
    elif head in ("forall", "exists", ":new"):
        literals(f[2], positive, out)
    elif head == "when":
        literals(f[1], True, out)
        literals(f[2], positive, out)
    elif head in ("increase", "decrease", "assign", "="):
        pass
    else:
        out.append((positive, f))
    return out


def monotone_candidate(a):
    for c in conjuncts(a.pre):
        if c[0] in ("not", "or", "imply", "forall", "exists", "when"):
            return False
    adds = []
    for c in conjuncts(a.eff):
        if c[0] in ("not", ":new", "when", "forall"):
            return False
        if c[0] in ("increase",):
            continue
        adds.append(c)
    return bool(adds)


def main():
    args = [x for x in sys.argv[1:] if not x.startswith("--")]
    info_file = None
    if "--info" in sys.argv:
        info_file = sys.argv[sys.argv.index("--info") + 1]
        args.remove(info_file)
    dom_in, prob_in, dom_out, prob_out = args
    dom = parse(tokenize(open(dom_in).read()))
    prob = parse(tokenize(open(prob_in).read()))

    actions = [Action(x) for x in dom if isinstance(x, list) and x[0] == ":action"]
    derived = [x for x in dom if isinstance(x, list) and x[0] == ":derived"]
    goal = next((x for x in prob if isinstance(x, list) and x[0] == ":goal"), [":goal", []])
    preds = {}
    for x in dom:
        if isinstance(x, list) and x[0] == ":predicates":
            for p in x[1:]:
                preds[p[0]] = typed_list(p[1:])

    # Predicates that are deleted or tested negatively anywhere.
    fragile = set()
    for a in actions:
        fragile |= {atom[0] for pos, atom in literals(a.pre) if not pos}
        fragile |= {atom[0] for pos, atom in literals(a.eff) if not pos}
        # Conditions of conditional effects count as positive tests only.
    for d in derived:
        fragile |= {atom[0] for pos, atom in literals(d[2]) if not pos}
        fragile.add(d[1][0])  # already derived: leave alone
    fragile |= {atom[0] for pos, atom in literals(goal[1]) if not pos}

    mono = [a for a in actions if monotone_candidate(a)]
    changed = True
    while changed:
        changed = False
        for a in list(mono):
            if any(c[0] in fragile for c in conjuncts(a.eff) if c[0] != "increase"):
                mono.remove(a)
                changed = True
    split = sorted({c[0] for a in mono for c in conjuncts(a.eff) if c[0] != "increase"})

    info = {"monotone_actions": sorted({a.name for a in mono}), "split_predicates": split}
    if info_file:
        json.dump(info, open(info_file, "w"))
    sys.stderr.write("monotone actions: %d of %d; split predicates: %s\n"
                     % (len(mono), len(actions), " ".join(split) or "-"))

    if "--monotone-only" in sys.argv:
        # The original task restricted to its monotone actions (used to
        # re-derive the facts a compiled plan relies on).
        dom = [x for x in dom if not (isinstance(x, list) and x[0] == ":action" and
                                      not any(x is m.sexp for m in mono))]
        mono = []
    if mono:
        base = lambda p: p + "--base"

        def rebase(e):
            """Rename add effects over split predicates to the base predicate."""
            if not e or isinstance(e, str):
                return e
            if e[0] in ("and", "forall", "when", ":new"):
                keep = 1 if e[0] == "and" else 2
                return e[:keep] + [rebase(x) for x in e[keep:]]
            if e[0] in split:
                return [base(e[0])] + e[1:]
            return e

        axioms = []
        for p in split:
            vs = [("?x%d" % i, t) for i, (_, t) in enumerate(preds[p])]
            axioms.append([":derived", [p] + untyped(vs), [base(p)] + [v for v, _ in vs]])
        for a in mono:
            for c in conjuncts(a.eff):
                if c[0] == "increase":
                    continue
                types = dict(a.params)
                head_args, eqs, used = [], [], set()
                for i, t in enumerate(c[1:]):
                    if t.startswith("?") and t not in used:
                        used.add(t)
                        head_args.append((t, types[t]))
                    else:
                        h = "?h%d" % i
                        head_args.append((h, preds[c[0]][i][1]))
                        eqs.append(["=", h, t])
                rest = [(n, t) for n, t in a.params if n not in used]
                body = conjuncts(a.pre) + eqs
                body = ["and"] + body if len(body) != 1 else body[0]
                if body == ["and"]:
                    # No condition: the head variables range over their types.
                    body = ["=", head_args[0][0], head_args[0][0]] if head_args else None
                if rest:
                    body = ["exists", untyped(rest), body]
                axioms.append([":derived", [c[0]] + untyped(head_args), body])

        new_dom = []
        inserted = False
        for x in dom:
            if isinstance(x, list) and x[0] == ":requirements":
                extra = [r for r in (":derived-predicates", ":existential-preconditions",
                                     ":equality") if r not in x]
                x = x + extra
            if isinstance(x, list) and x[0] == ":predicates":
                x = x + [[base(p)] + untyped(preds[p]) for p in split]
            if isinstance(x, list) and x[0] == ":action":
                if not inserted:
                    new_dom += axioms
                    inserted = True
                a = Action(x)
                if any(a.sexp is m.sexp for m in mono):
                    continue
                x = [rebase(y) if i > 0 and x[i - 1] == ":effect" else y
                     for i, y in enumerate(x)]
            new_dom.append(x)
        dom = new_dom
        prob = [[":init"] + [rebase(f) for f in x[1:]]
                if isinstance(x, list) and x[0] == ":init" else x for x in prob]

    open(dom_out, "w").write(dump(dom) + "\n")
    open(prob_out, "w").write(dump(prob) + "\n")


if __name__ == "__main__":
    main()
