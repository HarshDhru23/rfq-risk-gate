"""Run under taskset. Raw counter values in the CSV are totals over 'samples' events."""
import argparse
import csv
import hashlib
import json
import math
import os
import statistics
import subprocess
from pathlib import Path

from generate import generate


def cases(mode):
    for groups in (0, 1, 8, 17):
        yield f"burst{groups}", ["pool", "map"]
        if mode in ("speed", "counters"):
            for products in (300, 4096):
                yield f"cache{products}g{groups}", ["pool", "nested"]
    yield "mixed", ["pool", "map", "totals"]
    for pct in (25, 85):
        yield f"churn{pct}", ["pool", "map"]
    if mode in ("speed", "counters"):
        yield "dealer", ["pool", "map", "nested", "totals"]
    if mode != "allocations":
        for rate in (0, 5, 50):
            for where in ("first", "last"):
                yield f"{where}{rate}", ["pool", "scan"]


def record_host(output, build):
    cpu, = os.sched_getaffinity(0)
    base = Path(f"/sys/devices/system/cpu/cpu{cpu}")
    with output.open("w") as f:
        print(f"CPU={cpu}", file=f, flush=True)
        for command in (["git", "rev-parse", "HEAD"], ["git", "status", "--short"],
                        ["uname", "-sr"], ["lscpu"], ["c++", "--version"]):
            subprocess.run(command, stdout=f, check=True)
        for path in (Path("/etc/os-release"), base / "topology/thread_siblings_list",
                     base / "cpufreq/scaling_governor", base / "cpufreq/energy_performance_preference",
                     build / "CMakeFiles/risk_lab.dir/flags.make"):
            if path.exists():
                print(path, path.read_text().strip(), file=f)


def run(args):
    if len(os.sched_getaffinity(0)) != 1:
        raise SystemExit("pin this command to one CPU with taskset")
    root = args.output / "cases"
    if not (root / "manifest.json").exists():
        generate(root, args.seed)
    manifest = json.loads((root / "manifest.json").read_text())
    if manifest["mixed"]["seed"] != args.seed:
        raise SystemExit("use a fresh output directory for another seed")
    subprocess.run([args.build / "dealer", root, str(args.seed)], check=True)
    manifest["dealer"] = dict(events=len((root / "dealer.trace").read_text().splitlines()), skip=0,
                              hashes={p.suffix: hashlib.sha256(p.read_bytes()).hexdigest()
                                      for p in root.glob("dealer.*")})
    for name, config in manifest.items():
        for suffix, expected in config["hashes"].items():
            if hashlib.sha256((root / (name + suffix)).read_bytes()).hexdigest() != expected:
                raise SystemExit(f"changed fixture {name}{suffix}")
    (root / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    if args.mode == "peers":
        revision = subprocess.check_output(["git", "-C", "third_party/tickrail", "rev-parse", "HEAD"],
                                           text=True).strip()
        if revision != "d4e4ee7ebf3fbdca9fc9b6bbc3cedbf62974fb83":
            raise SystemExit("expected the Tickrail revision in PLAN.md")
    lab = args.build / ("risk_alloc" if args.mode == "allocations" else "risk_lab")
    target = args.output / f"{args.mode}.csv"
    if target.exists():
        raise SystemExit(f"{target} already exists")
    record_host(args.output / f"{args.mode}.host.txt", args.build)
    with target.with_suffix(".partial").open("w") as file:
        writer = csv.writer(file)
        writer.writerow(["case", "engine", "run", "pass", "metric", "value", "samples"])

        def measure(case, engine, iteration, mode, count, label):
            if engine in ("release", "odd"):
                binary = (args.baseline if engine == "release" else args.build) / "risk_lab"
                cmd = [binary, "pool", root / case, mode, str(count), str(manifest[case]["skip"])]
            elif engine == "tickrail":
                cmd = [args.tickrail, root / case, mode, str(count)]
            elif mode == "timer":
                cmd = [lab, mode]
            else:
                cmd = [lab, engine, root / case, mode, str(count), str(manifest[case]["skip"])]
            result = subprocess.run(cmd, capture_output=True, text=True)
            if result.returncode:
                raise SystemExit(f"seed={args.seed} {cmd}: {result.stderr}")
            metrics = {}
            for key, value, n in csv.reader(result.stdout.splitlines()):
                writer.writerow([case, engine, iteration, label, key, value, n])
                metrics[key] = float(value)
            if mode == "load":
                writer.writerow([case, engine, iteration, label, "offered_per_second", count, 1])
            file.flush()
            return metrics

        def pair(case, engines, mode, count, label, runs=10):
            print(case, label, flush=True)
            results = []
            for i in range(1, runs + 1):
                for engine in engines if i % 2 else reversed(engines):
                    results.append((engine, measure(case, engine, i, mode, count, label)))
            return results

        if args.mode == "buckets":
            for case, count in [("churn25", 40), ("churn85", 40), ("dealer", 12),
                                ("mixed", 4), ("burst0", 2000), ("burst17", 2000)]:
                pair(case, ["release", "odd"], "speed", count, "speed")
            for case in ("churn25", "churn85"):
                pair(case, ["release", "odd"], "latency", 250, "latency")
        elif args.mode == "peers":
            engines = ["pool", "tickrail"]
            for case, count in [("burst0", 2000), ("mixed", 5)]:
                pair(case, engines, "speed", count, "speed")
            times = {engine: [] for engine in engines}
            for engine, row in pair("mixed", engines, "load", 10**9, "saturated"):
                times[engine].append(row["completion_ns"])
            capacity = 10**9 * manifest["mixed"]["events"] / max(map(statistics.median, times.values()))
            for pct in (50, 80, 95):
                rate = int(capacity * pct / 100)
                print(pct, rate, flush=True)
                pair("mixed", engines, "load", rate, str(pct))
        else:
            if args.mode == "latency":
                measure("timer", "clock", 1, "timer", 1, "latency")
            for name, engines in cases(args.mode):
                config = manifest[name]
                count = math.ceil(600000 / (config["events"] - config["skip"]))
                runs = 10
                if args.mode == "allocations":
                    count = runs = 1
                if args.mode == "latency":
                    # Report p99.9 only for series that actually reach a million observations.
                    count = 3334 if name.startswith("burst") else 50 if name == "mixed" else 250
                    if name.startswith(("first", "last")):
                        count = 100
                pair(name, engines, args.mode, count, args.mode, runs)
    target.with_suffix(".partial").replace(target)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    parser.add_argument("mode", choices=["speed", "counters", "latency", "allocations", "peers", "buckets"])
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--build", type=Path, default=Path("build-release"))
    parser.add_argument("--baseline", type=Path, default=Path("build-before"))
    parser.add_argument("--tickrail", type=Path, default=Path("build-rust/release/tickrail-bench"))
    run(parser.parse_args())
