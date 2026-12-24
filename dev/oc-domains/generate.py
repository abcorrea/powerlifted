#! /usr/bin/env python3
"""Instance generator for the object-creation domains in this directory.

Usage: generate.py DOMAIN [--seed N] [domain-specific options] > problem.pddl
       generate.py --all        (re)writes the p01..p15 files of every domain

All instances are solvable by construction (see the comments per domain).
"""

import argparse
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def problem(name, domain, objects, init, goal):
    lines = ["(define (problem %s)" % name, "  (:domain %s)" % domain, "  (:objects"]
    lines += ["    %s - %s" % (" ".join(objs), typ) for typ, objs in objects if objs]
    lines += ["  )", "  (:init", "    (= (total-cost) 0)"]
    lines += ["    " + a for a in init]
    lines += ["  )", "  (:goal %s)" % goal, "  (:metric minimize (total-cost))", ")"]
    return "\n".join(lines) + "\n"


def cutting_stock(rng, name, orders=4, max_len=8, stock=1):
    """Order lengths are at most the largest stock length, so buying one
    stock rod per order and cutting it always works."""
    lens = ["l%d" % i for i in range(1, max_len + 1)]
    init = ["(SUM l%d l%d l%d)" % (a, b, a + b)
            for a in range(1, max_len + 1) for b in range(a, max_len + 1)
            if a + b <= max_len]
    stock_lens = sorted(set([max_len] + rng.sample(range(2, max_len), stock - 1)))
    init += ["(STOCK-LENGTH l%d)" % s for s in stock_lens]
    ords = ["o%d" % i for i in range(1, orders + 1)]
    init += ["(wants %s l%d)" % (o, rng.randint(1, max_len - 1)) for o in ords]
    goal = "(and %s)" % " ".join("(fulfilled %s)" % o for o in ords)
    return problem(name, "cutting-stock", [("len", lens), ("order", ords)], init, goal)


def graph_coloring(rng, name, vertices=8, density=0.3, precolored=0):
    """Always solvable: a fresh colour per vertex is a plan."""
    vs = ["v%d" % i for i in range(1, vertices + 1)]
    edges = [(a, b) for i, a in enumerate(vs) for b in vs[i + 1:]
             if rng.random() < density]
    init = []
    for a, b in edges:
        init += ["(EDGE %s %s)" % (a, b), "(EDGE %s %s)" % (b, a)]
    colors = []
    if precolored:
        # Pre-colour an independent set with one initial colour and, if
        # more are requested, a second independent set with another.
        adj = {v: set() for v in vs}
        for a, b in edges:
            adj[a].add(b)
            adj[b].add(a)
        free = list(vs)
        rng.shuffle(free)
        for ci in range(min(2, precolored)):
            c = "c%d" % (ci + 1)
            colors.append(c)
            init.append("(available %s)" % c)
            chosen = []
            for v in list(free):
                if len(chosen) >= max(1, vertices // 6):
                    break
                if not adj[v] & set(chosen):
                    chosen.append(v)
                    free.remove(v)
            init += ["(colored %s %s)" % (v, c) for v in chosen]
            init += ["(painted %s)" % v for v in chosen]
    goal = "(forall (?v - vertex) (painted ?v))"
    return problem(name, "graph-coloring", [("vertex", vs), ("color", colors)], init, goal)


def relay_network(rng, name, width=4, height=3, pairs=1, blocked=0.1, ports=3):
    """Grid map. Terminals stand on distinct sites; non-terminal sites are
    buildable unless blocked. Blocked sites are chosen so that the
    buildable-or-terminal sites stay connected; terminals have as many
    ports as they have neighbours, so a relay chain between the two
    terminals of a pair always exists."""
    sites = [(x, y) for x in range(width) for y in range(height)]
    sname = lambda s: "s%d-%d" % s

    def neighbours(s):
        x, y = s
        return [t for t in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1))
                if 0 <= t[0] < width and 0 <= t[1] < height]

    def connected(alive):
        alive = set(alive)
        start = next(iter(alive))
        seen, todo = {start}, [start]
        while todo:
            for t in neighbours(todo.pop()):
                if t in alive and t not in seen:
                    seen.add(t)
                    todo.append(t)
        return seen == alive

    terms = rng.sample(sites, 2 * pairs)
    alive = set(sites)
    candidates = [s for s in sites if s not in terms]
    rng.shuffle(candidates)
    for s in candidates[:int(blocked * len(sites) + 0.5)]:
        if connected(alive - {s}):
            alive.discard(s)
    maxp = max(ports, 4)
    counts = ["k%d" % i for i in range(maxp + 1)]
    init = ["(PRED k%d k%d)" % (i, i - 1) for i in range(1, maxp + 1)]
    init.append("(RELAY-PORTS k%d)" % ports)
    for s in sorted(alive):
        for t in neighbours(s):
            if t in alive:
                init.append("(ADJACENT %s %s)" % (sname(s), sname(t)))
        if s not in terms:
            init.append("(BUILDABLE %s)" % sname(s))
    nodes = ["t%d" % i for i in range(1, 2 * pairs + 1)]
    for n, s in zip(nodes, terms):
        init.append("(at %s %s)" % (n, sname(s)))
        init.append("(free-ports %s k4)" % n)
    goal = "(and %s)" % " ".join("(connected t%d t%d)" % (2 * i + 1, 2 * i + 2)
                                 for i in range(pairs))
    return problem(name, "relay-network",
                   [("site", [sname(s) for s in sorted(alive)]), ("node", nodes),
                    ("count", counts)], init, goal)


def staffing(rng, name, tasks=6, skills=3, max_req=2, prereq=0.2, cap=3, gen_cap=2):
    """Prerequisites form a DAG (edges go from lower to higher task
    index); a generalist can do any task, so hiring generalists in
    topological order is always a plan."""
    ts = ["t%d" % i for i in range(1, tasks + 1)]
    ss = ["sk%d" % i for i in range(1, skills + 1)]
    maxc = max(cap, gen_cap)
    init = ["(PRED k%d k%d)" % (i, i - 1) for i in range(1, maxc + 1)]
    init += ["(SPECIALIST-CAPACITY k%d)" % cap, "(GENERALIST-CAPACITY k%d)" % gen_cap]
    for t in ts:
        for s in rng.sample(ss, rng.randint(1, min(max_req, skills))):
            init.append("(REQUIRES %s %s)" % (t, s))
    for i, p in enumerate(ts):
        for t in ts[i + 1:]:
            if rng.random() < prereq:
                init.append("(PREREQ %s %s)" % (p, t))
    goal = "(forall (?t - task) (done ?t))"
    return problem(name, "staffing",
                   [("task", ts), ("skill", ss),
                    ("count", ["k%d" % i for i in range(maxc + 1)])], init, goal)


GENERATORS = {
    "cutting-stock": cutting_stock,
    "graph-coloring": graph_coloring,
    "relay-network": relay_network,
    "staffing": staffing,
}

# Parameters of the shipped instances p01..p15, roughly by size.
SUITES = {
    "cutting-stock": [dict(orders=o, max_len=m, stock=s) for o, m, s in [
        (2, 5, 1), (3, 6, 1), (4, 6, 1), (4, 8, 2), (5, 8, 1), (6, 8, 2), (6, 10, 2),
        (8, 10, 1), (8, 12, 2), (10, 12, 2), (12, 12, 3), (12, 16, 2), (15, 16, 3),
        (18, 20, 3), (24, 20, 3)]],
    "graph-coloring": [dict(vertices=v, density=d, precolored=p) for v, d, p in [
        (5, 0.4, 0), (6, 0.5, 0), (8, 0.3, 0), (8, 0.5, 1), (10, 0.3, 0), (10, 0.5, 2),
        (12, 0.3, 1), (14, 0.3, 0), (16, 0.25, 2), (20, 0.2, 0), (20, 0.4, 1),
        (25, 0.2, 2), (30, 0.2, 0), (40, 0.15, 1), (50, 0.15, 2)]],
    "relay-network": [dict(width=w, height=h, pairs=p, blocked=b, ports=k) for w, h, p, b, k in [
        (3, 2, 1, 0.0, 3), (3, 3, 1, 0.1, 3), (4, 3, 1, 0.1, 3), (4, 4, 1, 0.15, 3),
        (4, 4, 2, 0.1, 3), (5, 4, 2, 0.15, 3), (5, 5, 2, 0.15, 2), (5, 5, 3, 0.1, 3),
        (6, 5, 2, 0.2, 3), (6, 6, 3, 0.15, 3), (7, 6, 3, 0.2, 2), (7, 7, 4, 0.15, 3),
        (8, 8, 4, 0.2, 3), (10, 8, 5, 0.15, 3), (12, 10, 6, 0.2, 3)]],
    "staffing": [dict(tasks=t, skills=s, max_req=r, prereq=p, cap=c) for t, s, r, p, c in [
        (3, 2, 1, 0.3, 2), (4, 2, 2, 0.3, 2), (5, 3, 2, 0.2, 3), (6, 3, 2, 0.2, 3),
        (7, 3, 2, 0.3, 3), (8, 4, 2, 0.2, 3), (9, 4, 3, 0.2, 3), (10, 4, 2, 0.2, 4),
        (12, 4, 3, 0.15, 4), (14, 5, 2, 0.15, 4), (16, 5, 3, 0.15, 4), (20, 5, 3, 0.1, 5),
        (25, 6, 3, 0.1, 5), (30, 6, 3, 0.1, 5), (40, 8, 3, 0.05, 6)]],
}


def write_all():
    for domain, suite in SUITES.items():
        for i, params in enumerate(suite, 1):
            name = "%s-p%02d" % (domain, i)
            text = GENERATORS[domain](random.Random(1000 * i + len(domain)), name, **params)
            header = ";; generate.py %s --seed %d %s\n" % (
                domain, 1000 * i + len(domain),
                " ".join("--%s %s" % kv for kv in params.items()))
            with open(os.path.join(HERE, domain, "p%02d.pddl" % i), "w") as f:
                f.write(header + text)


def main():
    if "--all" in sys.argv:
        write_all()
        return
    p = argparse.ArgumentParser()
    p.add_argument("domain", choices=sorted(GENERATORS))
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--name", default=None)
    args, rest = p.parse_known_args()
    params = {}
    for key, value in zip(rest[::2], rest[1::2]):
        params[key.lstrip("-").replace("-", "_")] = float(value) if "." in value else int(value)
    sys.stdout.write(GENERATORS[args.domain](
        random.Random(args.seed), args.name or args.domain + "-gen", **params))


if __name__ == "__main__":
    main()
