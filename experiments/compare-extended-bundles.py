#!/usr/bin/env python3
"""Compare matched local and extended bundle policies on synthetic thresholds."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import statistics
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent
INPUTS = ROOT / "raw" / "ranking" / "inputs"
THRESHOLDS = (5, 10, 25)
MULTIPLIER = "2.569665481567383"
CASES = (("global", 1), ("global", 3), ("click", 5), ("click", 7),
         ("both", 5), ("both", 7))


def fixture(text, scenario):
    lines = []
    for line in text.splitlines():
        lines.append(line)
        if line.startswith("g:") and scenario in ("global", "both"):
            lines.extend(f"a:{index} {MULTIPLIER} 1" for index in THRESHOLDS)
        if line.startswith("k:") and scenario in ("click", "both"):
            lines.extend(f"q:income {index} {MULTIPLIER}" for index in THRESHOLDS)
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if not args.executable.is_file():
        parser.error("executable does not exist")
    if args.output.exists():
        parser.error("output already exists")
    git = lambda *cmd: subprocess.run(["git", "-C", str(ROOT.parent), *cmd], check=True,
                                      capture_output=True, text=True).stdout.strip()
    result = {
        "revision": git("rev-parse", "HEAD"), "worktree_dirty": bool(git("status", "--porcelain")),
        "executable_sha256": hashlib.sha256(args.executable.read_bytes()).hexdigest(),
        "input_sha256": {str(p.relative_to(INPUTS)).replace("\\", "/"): hashlib.sha256(p.read_bytes()).hexdigest()
                         for p in sorted(INPUTS.rglob("*.txt"))},
        "platform": platform.platform(), "logical_processors": os.cpu_count(),
        "method": "One process per run; sequential alternating policy order; trace enabled; no optimizer.",
        "fixtures": {}, "cases": [],
    }
    original = (INPUTS / "economy_9.txt").read_text(encoding="utf-8")
    with tempfile.TemporaryDirectory(prefix="extended-bundles-") as temp:
        folder = Path(temp)
        shutil.copytree(INPUTS, folder / "inputs")
        for scenario, mask in CASES:
            rules = fixture(original, scenario)
            (folder / "inputs" / "economy_9.txt").write_text(rules, encoding="utf-8")
            result["fixtures"][scenario] = rules
            policies = ("bundle-prestige", "extended-bundle-prestige") if mask & 2 else ("bundle", "extended-bundle")
            rows = {policy: [] for policy in policies}
            for variation in range(13):
                order = policies if variation % 2 == 0 else policies[::-1]
                for policy in order:
                    out = folder / "run.json"
                    if out.exists():
                        out.unlink()
                    env = {k: v for k, v in os.environ.items() if not k.startswith("EXPERIMENT_")}
                    env.update(PICK_ID=str(variation), PICK_STRATEGY="opportunist",
                               EXPERIMENT_POLICY=policy, EXPERIMENT_TRACE="1")
                    run = subprocess.run([str(args.executable.resolve()), str(folder / "inputs"), str(out), str(mask)],
                                         env=env, capture_output=True, text=True)
                    if run.returncode or not out.exists():
                        raise RuntimeError(f"{scenario} {mask} {variation} {policy}: {run.returncode} {run.stderr}")
                    data = json.loads(out.read_text(encoding="utf-8"))
                    if len(data["rows"]) != 1 or data["rows"][0].get("variation") != variation:
                        raise ValueError(f"Unexpected result for {scenario} {mask} {variation} {policy}")
                    row = data["rows"][0]
                    if "score" not in row:
                        raise ValueError(f"Unscored result for {scenario} {mask} {variation} {policy}: {row}")
                    rows[policy].append(row)
            old, new = (rows[policy] for policy in policies)
            def counts(field):
                delta = [b[field] - a[field] for a, b in zip(old, new)]
                return {"median_delta": statistics.median(delta), "min_delta": min(delta),
                        "max_delta": max(delta), "higher": sum(x > 0 for x in delta),
                        "lower": sum(x < 0 for x in delta), "equal": sum(x == 0 for x in delta)}
            summary = {"fitness": counts("score"), "completion_seconds": counts("elapsed_seconds"),
                       "simulation_seconds": {p: sum(r["seconds"] for r in rows[p]) for p in policies}}
            result["cases"].append({"scenario": scenario, "mask": mask, "summary": summary, "rows": rows})
            print(f"{scenario} mask {mask}: {json.dumps(summary)}", flush=True)
    with args.output.open("x", encoding="utf-8") as file:
        json.dump(result, file, indent=2)
        file.write("\n")


if __name__ == "__main__":
    main()
