#! /usr/bin/env python3
"""Run planner configurations on the object-creation benchmarks.

Usage:
  dev/oc-bench.py --benchmarks PATH_TO/object-creation-benchmarks \
      --config NAME:SEARCH:EVALUATOR[:EXTRA ARGS] [--config ...] \
      [--time 60] [--memory 3500] [--jobs N] [--domains a,b] [--out results.json]
      [--validate]

Each config is "name:search:evaluator" optionally followed by ":" and extra
command-line arguments (space separated) passed to powerlifted.py. The
translation of each instance is done once and cached, so the time limit
applies to the search component only.
"""

import argparse
import json
import os
import re
import resource
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOMAINS = ["cluster-management", "comm-ring", "logistics-company",
           "settlers-object-creation"]
NOT_INSTANCES = {"domain.pddl", "domain-original.pddl"}


def instances(bench, domains):
    for d in domains:
        path = os.path.join(bench, d)
        for f in sorted(os.listdir(path)):
            if f.endswith(".pddl") and f not in NOT_INSTANCES:
                yield d, f[:-5], os.path.join(path, "domain.pddl"), os.path.join(path, f)


TRANSLATE_ARGS = []


def translate(workdir, dom, name, domain, problem):
    # Translator options are part of the cache key.
    tag = "".join(a.replace("-", "") for a in TRANSLATE_ARGS)
    out = os.path.join(workdir, "%s-%s%s.lifted" % (dom, name, "-" + tag if tag else ""))
    if not os.path.exists(out):
        cmd = [sys.executable, os.path.join(REPO, "src", "translator", "translate.py"),
               domain, problem, "--output-file", out] + TRANSLATE_ARGS
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if r.returncode != 0 or not os.path.exists(out):
            # Fall back to the build copy of the translator.
            cmd[1] = os.path.join(REPO, "builds", "release", "translator", "translate.py")
            r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return out if os.path.exists(out) else None


def grab(pattern, text, cast=float):
    m = re.findall(pattern, text)
    return cast(m[-1]) if m else None


def classify(code, solved):
    """Outcome of a run. Crashes (signals such as SIGSEGV = -11, critical
    errors, unknown exit codes) must not be mistaken for timeouts."""
    if solved and code == 0:
        return "solved"
    if code in (23, -24, -9):       # SEARCH_OUT_OF_TIME, SIGXCPU, SIGKILL
        return "timeout"
    if code == 22:                  # SEARCH_OUT_OF_MEMORY
        return "memory"
    if code in (11, 12):            # unsolvable / unsolved incomplete
        return "exhausted"
    return "crash"


def run_one(args, workdir, config, inst):
    cname, search, evaluator, extra = config
    dom, name, domain, problem = inst
    lifted = translate(workdir, dom, name, domain, problem)
    res = {"config": cname, "domain": dom, "instance": name, "solved": False}
    if lifted is None:
        res["error"] = "translate"
        return res
    plan = os.path.join(workdir, "plan-%s-%s-%s" % (cname, dom, name))
    cmd = [args.binary or os.path.join(REPO, "builds", "release", "search", "search"),
           "-f", lifted, "-s", search, "-e", evaluator, "-g", args.generator,
           "--seed", "1", "--plan-file", plan] + extra

    def limits():
        mem = args.memory * 1024 * 1024
        resource.setrlimit(resource.RLIMIT_AS, (mem, mem))
        resource.setrlimit(resource.RLIMIT_CPU, (args.time, args.time + 2))

    start = time.time()
    try:
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           preexec_fn=limits, timeout=args.time * 3 + 30)
        out = r.stdout.decode(errors="replace")
        code = r.returncode
    except subprocess.TimeoutExpired as e:
        out = (e.stdout or b"").decode(errors="replace")
        code = -9
    res["wall"] = round(time.time() - start, 2)
    res["code"] = code
    res["solved"] = "Solution found." in out
    res["status"] = classify(code, res["solved"])
    res["cost"] = grab(r"Total plan cost: (\d+)", out, int)
    res["length"] = grab(r"Plan length: (\d+)", out, int)
    res["expanded"] = grab(r"Expanded (\d+) state", out, int)
    res["generated"] = grab(r"Generated (\d+) state", out, int)
    res["time"] = grab(r"Total time: ([\d.e+-]+)", out)
    res["h0"] = grab(r"Initial heuristic value (\d+)", out, int)
    res["registered"] = grab(r"Number of registered states: (\d+)", out, int)
    res["validated"] = "Plan validation: OK" in out
    sym = dict(re.findall(r"Symmetry: ([^:\n]+): ([\d.e+-]+)", out))
    if sym:
        res["symmetry"] = sym
    res["h0_time"] = grab(r"Time to evaluate initial state: ([\d.e+-]+)s", out)
    res["evaluations"] = grab(r"Evaluations: (\d+)", out, int)
    if not res["solved"]:
        res["tail"] = out[-300:]
    if args.validate and res["solved"]:
        # Replay the plan with the independent checker (dev/oc-validate.py).
        v = subprocess.run([sys.executable, os.path.join(REPO, "dev", "oc-validate.py"),
                            lifted, plan], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        res["valid"] = v.returncode == 0 and b"Plan valid" in v.stdout
        if not res["valid"]:
            sys.stderr.write("INVALID PLAN: %s %s %s\n" % (cname, dom, name))
    if os.path.exists(plan):
        os.remove(plan)
    # Stream one line per finished run so partial results survive a kill.
    sys.stderr.write("%s %s %s: %s\n" % (
        cname, dom, name,
        "cost=%s exp=%s t=%s" % (res["cost"], res["expanded"], res["time"])
        if res["solved"] else "unsolved [%s, exit code %s]" % (res["status"], code)))
    if res["status"] == "crash":
        sys.stderr.write("CRASH: %s %s %s exit code %s\n" % (cname, dom, name, code))
    sys.stderr.flush()
    if args.out:
        with open(args.out + ".jsonl", "a") as f:
            f.write(json.dumps(res) + "\n")
    return res


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--benchmarks", required=True)
    p.add_argument("--config", action="append", required=True)
    p.add_argument("--time", type=int, default=60)
    p.add_argument("--memory", type=int, default=3500, help="MiB")
    p.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 1))
    p.add_argument("--domains", default=",".join(DOMAINS))
    p.add_argument("--generator", default="yannakakis")
    p.add_argument("--out", default=None)
    p.add_argument("--workdir", default=None)
    p.add_argument("--binary", default=None,
                   help="search binary (default: builds/release/search/search); "
                        "benchmark a copy to keep building while runs are going")
    p.add_argument("--validate", action="store_true",
                   help="replay every plan with dev/oc-validate.py")
    p.add_argument("--translate-args", default="",
                   help="extra translator options (space separated), e.g. "
                        "--translate-args=--expand-goal-quantifiers")
    args = p.parse_args()
    TRANSLATE_ARGS.extend(args.translate_args.split())

    configs = []
    for c in args.config:
        parts = c.split(":", 3)
        configs.append((parts[0], parts[1], parts[2],
                        parts[3].split() if len(parts) > 3 else []))
    workdir = args.workdir or tempfile.mkdtemp(prefix="oc-bench-")
    os.makedirs(workdir, exist_ok=True)
    insts = list(instances(args.benchmarks, args.domains.split(",")))

    # Translate sequentially first (cached), then run searches in parallel.
    for inst in insts:
        translate(workdir, *inst)
    jobs = [(c, i) for c in configs for i in insts]
    with ThreadPoolExecutor(args.jobs) as ex:
        results = list(ex.map(lambda j: run_one(args, workdir, j[0], j[1]), jobs))

    if args.out:
        with open(args.out, "w") as f:
            json.dump(results, f, indent=1)

    doms = args.domains.split(",")
    print("%-28s" % "config" + "".join("%-22s" % d[:20] for d in doms) + "total")
    for c in configs:
        row, tot = "%-28s" % c[0], 0
        for d in doms:
            rs = [r for r in results if r["config"] == c[0] and r["domain"] == d]
            s = [r for r in rs if r["solved"]]
            tot += len(s)
            cost = sum(r["cost"] or 0 for r in s)
            row += "%-22s" % ("%d/%d (c=%d)" % (len(s), len(rs), cost))
        print(row + str(tot))
    print()
    print("Unsolved runs by outcome (a crash is a bug, not a timeout):")
    for c in configs:
        rs = [r for r in results if r["config"] == c[0] and not r["solved"]]
        counts = {}
        for r in rs:
            counts[r.get("status", "?")] = counts.get(r.get("status", "?"), 0) + 1
        crashed = ["%s/%s(%s)" % (r["domain"][:8], r["instance"], r.get("code"))
                   for r in rs if r.get("status") == "crash"]
        print("%-28s" % c[0] + " ".join("%s=%d" % kv for kv in sorted(counts.items()))
              + ("   CRASHES: " + " ".join(crashed) if crashed else ""))
    print()
    print("Per-instance (cost/expanded/time; '-' = unsolved):")
    for d, name, _, _ in insts:
        row = "%-12s %-34s" % (d[:11], name[:33])
        for c in configs:
            r = next(r for r in results if r["config"] == c[0]
                     and r["domain"] == d and r["instance"] == name)
            if r["solved"]:
                row += "%-26s" % ("%s/%s/%.1fs" % (r["cost"], r["expanded"], r["time"] or 0))
            else:
                row += "%-26s" % "-"
        print(row)


if __name__ == "__main__":
    main()
