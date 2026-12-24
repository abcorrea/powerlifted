#! /usr/bin/env python3
"""Consistency checks for the symmetry reduction over created objects
(--param sym-canonical=1, see src/search/symmetry/canonicalizer.h).

Usage:
  dev/sym-check.py --benchmarks PATH_TO/object-creation-benchmarks [--time 5]

For every instance and every variant of the canonicalization it checks that
  * every plan passes the replay validation built into the planner
    ("Plan validation: OK": each step is applicable in the plain successor
    generator and the final state is a goal state) and, independently, that
    the plan file names only created objects that exist at that point;
  * bfs finds plans of the same length and astar plans of the same cost with
    and without canonicalization (both are optimal in that measure);
  * canonicalization never registers more states than the plain search when
    both runs of an optimal search finish.
Instances that the plain configuration does not solve within the time limit
are skipped for the comparison (but validated if a variant solves them).
"""

import argparse
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "dev"))
bench = __import__("oc-bench")

VARIANTS = {
    "plain": ["--param", "sym-validate=1"],
    "sym": ["--param", "sym-canonical=1"],
    "sym-noir": ["--param", "sym-canonical=1", "--param", "sym-ir=0"],
    "sym-compact": ["--param", "sym-canonical=1", "--param", "sym-refine=0"],
    "sym-exact": ["--param", "sym-canonical=1", "--param", "sym-trace=1",
                  "--param", "sym-leaves=50"],
    # Canonicalization plus garbage collection (symmetry/garbage.h).
    "gc": ["--param", "p3-gc=1"],
}
SEARCHES = [("bfs", "blind"), ("astar", "blind"), ("gbfs", "goalcount"),
            ("lazy", "goalcount"), ("bfws1", "goalcount"), ("iw1", "goalcount")]


def check_plan_file(path, num_objects_hint=None):
    """Created objects must be introduced before they are used, with
    consecutive indices (the plain semantics of the successor generator)."""
    known, last = set(), None
    for line in open(path):
        if line.startswith(";"):
            continue
        action, _, created = line.partition(";[created objects:")
        for obj in re.findall(r"@NEW-OBJ-(\d+)", action):
            if int(obj) not in known:
                return "step uses unknown created object %s: %s" % (obj, line.strip())
        for obj in re.findall(r"@NEW-OBJ-(\d+)", created):
            obj = int(obj)
            if obj in known or (last is not None and obj != last + 1):
                return "bad index for created object %d: %s" % (obj, line.strip())
            known.add(obj)
            last = obj
    return None


def run(args, workdir, inst, search, evaluator, variant):
    dom, name, domain, problem = inst
    lifted = bench.translate(workdir, dom, name, domain, problem)
    plan = os.path.join(workdir, "plan-%s-%s-%s-%s" % (dom, name, search, variant))
    cmd = [os.path.join(REPO, "builds", "release", "search", "search"),
           "-f", lifted, "-s", search, "-e", evaluator, "-g", args.generator,
           "--plan-file", plan] + VARIANTS[variant]
    try:
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           timeout=args.time)
        out = r.stdout.decode(errors="replace")
        code = r.returncode
    except subprocess.TimeoutExpired:
        return None
    res = {"code": code, "solved": "Solution found." in out,
           "validated": "Plan validation: OK" in out,
           "cost": bench.grab(r"Total plan cost: (\d+)", out, int),
           "length": bench.grab(r"Plan length: (\d+)", out, int),
           "registered": bench.grab(r"Number of registered states: (\d+)", out, int),
           "differ": bench.grab(r"states with differing leaves: (\d+)", out, int),
           "plan_error": None}
    if res["solved"] and os.path.exists(plan):
        res["plan_error"] = check_plan_file(plan)
        os.remove(plan)
    return res


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--benchmarks", required=True)
    p.add_argument("--time", type=int, default=5)
    p.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 1))
    p.add_argument("--generator", default="yannakakis")
    p.add_argument("--domains", default=",".join(bench.DOMAINS))
    p.add_argument("--variants", default=",".join(VARIANTS),
                   help="comma-separated subset of: " + ", ".join(VARIANTS))
    args = p.parse_args()
    workdir = tempfile.mkdtemp(prefix="sym-check-")
    insts = list(bench.instances(args.benchmarks, args.domains.split(",")))
    for inst in insts:
        bench.translate(workdir, *inst)
    variants = [v for v in VARIANTS if v == "plain" or v in args.variants.split(",")]
    jobs = [(i, s, e, v) for i in insts for s, e in SEARCHES for v in variants]
    with ThreadPoolExecutor(args.jobs) as ex:
        results = list(ex.map(lambda j: run(args, workdir, *j), jobs))
    table = dict(zip([(j[0][0], j[0][1], j[1], j[3]) for j in jobs], results))

    errors, solved, compared, differ = [], 0, 0, 0
    for (dom, name, search, variant), r in table.items():
        if r is None:
            continue
        where = "%s %s %s %s" % (dom, name, search, variant)
        if r["code"] not in (0, 11, 12):
            errors.append("%s: exit code %s" % (where, r["code"]))
        if not r["solved"]:
            continue
        solved += 1
        if not r["validated"]:
            errors.append("%s: plan not validated" % where)
        if r["plan_error"]:
            errors.append("%s: %s" % (where, r["plan_error"]))
        differ += 1 if r["differ"] else 0
        base = table[(dom, name, search, "plain")]
        if variant == "plain" or base is None or not base["solved"]:
            continue
        compared += 1
        key = {"bfs": "length", "astar": "cost"}.get(search)
        if key and r[key] != base[key]:
            errors.append("%s: %s %s differs from plain %s" % (where, key, r[key], base[key]))
        if key and r["registered"] > base["registered"]:
            errors.append("%s: registered %s > plain %s"
                          % (where, r["registered"], base["registered"]))
    print("%d runs, %d solved, %d compared against plain, "
          "%d runs with non-automorphic ties (differing leaves)"
          % (len(table), solved, compared, differ))
    for e in errors:
        print("ERROR:", e)
    print("FAILED" if errors else "OK")
    sys.exit(1 if errors else 0)


if __name__ == "__main__":
    main()
