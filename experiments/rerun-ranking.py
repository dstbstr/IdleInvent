#!/usr/bin/env python3
"""Compare current Opportunist results with frozen ranking-study references."""

import argparse
import concurrent.futures
import hashlib
import itertools
import json
import math
import os
from pathlib import Path
import platform
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parent
ARCHIVE = ROOT / "raw" / "ranking"
METRICS = (
    "purchase_wait", "streak_length", "completion_time", "optimization_gain",
    "final_wait", "accelerating_stretches", "maximum_wait", "progression_phase",
    "prestige_count", "prestige_cycle", "purchase_rate", "forced_wait",
    "strategic_wait", "opening_click_share", "later_click_share",
)


def kendall(a, b):
    pairs = [(x, y) for x, y in zip(a, b) if x is not None and y is not None]
    c = d = tx = ty = 0
    for (x, y), (u, v) in itertools.combinations(pairs, 2):
        sx, sy = (x > u) - (x < u), (y > v) - (y < v)
        c += sx * sy > 0
        d += sx * sy < 0
        tx += sx == 0 and sy != 0
        ty += sy == 0 and sx != 0
    denominator = math.sqrt((c + d + tx) * (c + d + ty))
    return {"tau_b": (c - d) / denominator if denominator else None, "pairs": len(pairs)}


def load_archive(mask):
    path = ARCHIVE / ("plain-ranking-pilot.json" if mask == 0 else f"ranking-features-{mask}.json")
    data = json.loads(path.read_text(encoding="utf-8"))
    result = {}
    for strategy in ("reference", "opportunist"):
        rows = [r for r in data["rows"] if r["strategy"] == strategy]
        indexed = {r["variation"]: r for r in rows}
        if len(rows) != 13 or set(indexed) != set(range(13)) or len(indexed) != len(rows):
            raise ValueError(f"{path}: expected exactly one {strategy} row per candidate")
        result[strategy] = indexed
    if any("score" not in row for row in result["reference"].values()):
        raise ValueError(f"{path}: reference is incomplete")
    return result


def run_one(executable, scratch, mask, variation, policy):
    output = scratch / f"{mask}-{variation}.json"
    env = dict(os.environ, PICK_ID=str(variation), PICK_STRATEGY="opportunist")
    env["EXPERIMENT_POLICY"] = policy
    start = time.perf_counter()
    process = subprocess.run(
        [str(executable), str(ARCHIVE / "inputs"), str(output), str(mask)],
        env=env, capture_output=True, text=True,
    )
    wall = time.perf_counter() - start
    if process.returncode:
        return {"variation": variation, "strategy": "opportunist",
                "error": f"process exited {process.returncode}: {process.stderr.strip()}",
                "process_wall_seconds": wall}
    if not output.exists():
        return {"variation": variation, "strategy": "opportunist",
                "error": "process returned success without an output file", "process_wall_seconds": wall}
    rows = json.loads(output.read_text(encoding="utf-8"))["rows"]
    if len(rows) != 1 or rows[0]["variation"] != variation or rows[0]["strategy"] != "opportunist":
        raise ValueError(f"{output}: unexpected runner output")
    rows[0]["process_wall_seconds"] = wall
    return rows[0]


def equivalent(a, b):
    if isinstance(a, (int, float)) and not isinstance(a, bool) and isinstance(b, (int, float)) and not isinstance(b, bool):
        return math.isclose(a, b, rel_tol=1e-10, abs_tol=1e-10)
    if isinstance(a, list) and isinstance(b, list):
        return len(a) == len(b) and all(equivalent(x, y) for x, y in zip(a, b))
    if isinstance(a, dict) and isinstance(b, dict):
        return a.keys() == b.keys() and all(equivalent(a[k], b[k]) for k in a)
    return a == b


def summarize(rows, archive):
    reference, baseline = archive["reference"], archive["opportunist"]
    scored = [r for r in rows if "score" in r]
    ids = [r["variation"] for r in scored]
    target = sorted(reference, key=lambda i: (-reference[i]["score"], i))[:3]
    ranked = sorted(scored, key=lambda r: (-r["score"], r["variation"]))
    stable_fields = ("score", "elapsed_seconds", "actions", "measurements", "forced_seconds", "error")
    changed = [
        r["variation"] for r in rows
        if not all(equivalent(r.get(k), baseline[r["variation"]].get(k)) for k in stable_fields)
    ]
    attributes = {}
    for index, name in enumerate(METRICS):
        attributes[name] = {
            kind: kendall([r["measurements"][index][kind] for r in scored],
                          [reference[i]["measurements"][index][kind] for i in ids])
            for kind in ("value", "penalty")
        }
    return {
        "fitness": kendall([r["score"] for r in scored], [reference[i]["score"] for i in ids]),
        "top3_reference": target,
        "top3_recovered": len({r["variation"] for r in ranked[:3]} & set(target)),
        "top8_recovered": len({r["variation"] for r in ranked[:8]} & set(target)),
        "changed_from_archived_opportunist": changed,
        "simulation_seconds": sum(r.get("seconds", 0) for r in rows),
        "archived_simulation_seconds": sum(r.get("seconds", 0) for r in baseline.values()),
        "errors": [{"variation": r["variation"], "error": r["error"]} for r in rows if "error" in r],
        "attributes": attributes,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True, help="Built EconomyRankingExperiment executable")
    parser.add_argument("--output", type=Path, required=True, help="New JSON result file; existing files are not overwritten")
    parser.add_argument("--workers", type=int, default=min(8, os.cpu_count() or 1))
    parser.add_argument("--policy", choices=("baseline", "prestige-threshold", "milestone", "milestone-prestige", "bundle", "bundle-prestige", "extended-bundle", "extended-bundle-prestige"), default="baseline")
    parser.add_argument("--masks", type=int, nargs="+", default=list(range(8)), choices=range(8))
    args = parser.parse_args()
    if args.workers < 1:
        parser.error("--workers must be positive")
    if len(set(args.masks)) != len(args.masks):
        parser.error("--masks must be unique")
    if not args.executable.is_file():
        parser.error("executable does not exist")
    if args.output.exists():
        parser.error("output already exists")
    archives = {mask: load_archive(mask) for mask in args.masks}
    git = subprocess.run(
        ["git", "-C", str(ROOT.parent), "rev-parse", "HEAD"],
        capture_output=True, text=True, check=True,
    )
    status = subprocess.run(
        ["git", "-C", str(ROOT.parent), "status", "--porcelain"],
        capture_output=True, text=True, check=True,
    )
    started = time.perf_counter()
    results = {mask: [] for mask in args.masks}
    with tempfile.TemporaryDirectory(prefix="economy-ranking-") as temp:
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.workers) as executor:
            tasks = {
                executor.submit(run_one, args.executable.resolve(), Path(temp), mask, variation, args.policy): mask
                for mask in args.masks for variation in range(13)
            }
            for task in concurrent.futures.as_completed(tasks):
                results[tasks[task]].append(task.result())
    output = {
        "workers": args.workers,
        "policy": args.policy,
        "wall_seconds": time.perf_counter() - started,
        "platform": platform.platform(),
        "logical_processors": os.cpu_count(),
        "revision": git.stdout.strip(),
        "worktree_dirty": bool(status.stdout.strip()),
        "executable_sha256": hashlib.sha256(args.executable.read_bytes()).hexdigest(),
        "input_sha256": {
            str(path.relative_to(ARCHIVE)).replace("\\", "/"): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in sorted((ARCHIVE / "inputs").rglob("*.txt"))
        },
        "timing_note": "simulation_seconds excludes scoring; process wall includes startup; concurrent elapsed times overlap",
        "configurations": [],
    }
    for mask in args.masks:
        rows = sorted(results[mask], key=lambda r: r["variation"])
        output["configurations"].append({"feature_mask": mask, "summary": summarize(rows, archives[mask]), "rows": rows})
    with args.output.open("x", encoding="utf-8") as file:
        json.dump(output, file, indent=2)
        file.write("\n")
    for entry in output["configurations"]:
        summary = entry["summary"]
        print(f"mask {entry['feature_mask']}: tau={summary['fitness']['tau_b']}, "
              f"top3={summary['top3_recovered']}/3, top8={summary['top8_recovered']}/3, "
              f"simulation={summary['simulation_seconds']:.4f}s "
              f"(archived {summary['archived_simulation_seconds']:.4f}s), "
              f"changed={len(summary['changed_from_archived_opportunist'])}, errors={len(summary['errors'])}")
    print(f"Wall: {output['wall_seconds']:.3f}s; results: {args.output}")
    return int(any(c["summary"]["errors"] for c in output["configurations"]))


if __name__ == "__main__":
    raise SystemExit(main())
