#!/usr/bin/env python3
"""Compare optimizers from matched experimental Opportunist starts."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parent
INPUTS = ROOT / "raw" / "ranking" / "inputs"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True, help="New directory for independent run records")
    parser.add_argument("--cases", nargs="+", required=True, help="Matched feature-mask:variation pairs")
    parser.add_argument("--mode", choices=("forward-pass", "hill-climb"), default="forward-pass")
    parser.add_argument("--passes", type=int, default=1, help="Maximum completed passes; zero means convergence")
    parser.add_argument("--inputs", type=Path, default=INPUTS, help="Directory containing economy input snapshots")
    parser.add_argument("--policies", nargs=2, default=("prestige-threshold", "bundle-prestige"),
                        choices=("prestige-threshold", "bundle", "bundle-prestige",
                                 "extended-bundle", "extended-bundle-prestige"))
    args = parser.parse_args()
    if args.passes < 0:
        parser.error("--passes must be nonnegative")
    if not args.executable.is_file():
        parser.error("executable does not exist")
    if not args.inputs.is_dir():
        parser.error("input directory does not exist")
    if args.policies[0] == args.policies[1]:
        parser.error("policies must differ")
    cases = []
    for case in args.cases:
        try:
            mask, variation = map(int, case.split(":"))
        except ValueError:
            parser.error(f"invalid case: {case}")
        if not 0 <= mask <= 7 or not 0 <= variation <= 12 or (mask, variation) in cases:
            parser.error(f"unsupported or duplicate case: {case}")
        cases.append((mask, variation))
    args.output.mkdir(parents=True, exist_ok=False)
    git = lambda *command: subprocess.run(
        ["git", "-C", str(ROOT.parent), *command], capture_output=True, text=True, check=True
    ).stdout.strip()
    metadata = {
        "revision": git("rev-parse", "HEAD"),
        "worktree_dirty": bool(git("status", "--porcelain")),
        "platform": platform.platform(),
        "logical_processors": os.cpu_count(),
        "executable_sha256": hashlib.sha256(args.executable.read_bytes()).hexdigest(),
        "input_sha256": {
            str(path.relative_to(args.inputs)).replace("\\", "/"): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in sorted(args.inputs.rglob("*.txt"))
        },
        "cases": cases,
        "policies": args.policies,
        "optimizer": {"mode": args.mode, "max_passes": args.passes, "workers": 31, "restarts": 0},
    }
    (args.output / "metadata.json").write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
    failures = 0
    for index, (mask, variation) in enumerate(cases):
        policies = args.policies
        if index % 2:
            policies = policies[::-1]
        for policy in policies:
            print(f"Starting mask {mask}, variation {variation}, {policy}", flush=True)
            env = {key: value for key, value in os.environ.items() if not key.startswith("EXPERIMENT_")}
            env.update(PICK_ID=str(variation), PICK_STRATEGY="opportunist",
                       EXPERIMENT_POLICY=policy, EXPERIMENT_OPTIMIZE="1", EXPERIMENT_TRACE="1",
                       EXPERIMENT_OPTIMIZER_MODE=args.mode, EXPERIMENT_OPTIMIZER_PASSES=str(args.passes))
            with tempfile.TemporaryDirectory(prefix="economy-optimizer-") as temp:
                output = Path(temp) / "result.json"
                started = time.perf_counter()
                run = subprocess.run([str(args.executable.resolve()), str(args.inputs.resolve()), str(output), str(mask)],
                                     env=env, capture_output=True, text=True)
                record = {
                    "mask": mask, "variation": variation, "policy": policy, "exit_code": run.returncode,
                    "process_wall_seconds": time.perf_counter() - started,
                    "stdout": run.stdout, "stderr": run.stderr,
                    "result": json.loads(output.read_text(encoding="utf-8")) if output.exists() else None,
                }
            rows = record["result"]["rows"] if record["result"] else []
            if (run.returncode or len(rows) != 2 or rows[0].get("strategy") != "opportunist"
                    or rows[1].get("strategy") != "optimized" or any("error" in row for row in rows)
                    or not rows[1].get("optimizer_passes") or rows[1].get("replay_verified") is not True
                    or (args.passes == 0 and not rows[1].get("optimizer_converged"))
                    or (args.passes > 0 and rows[1]["optimizer_passes"] != args.passes
                        and not rows[1].get("optimizer_converged"))):
                failures += 1
                print("FAILED:", run.returncode, rows[-1].get("error") if rows else run.stderr, flush=True)
            else:
                print(f"Completed: {rows[0]['elapsed_seconds']} -> {rows[1]['elapsed_seconds']} simulated seconds; "
                      f"{rows[1]['optimizer_seconds']:.1f}s optimizer, {rows[1]['optimizer_passes']} passes, "
                      f"converged={rows[1]['optimizer_converged']}", flush=True)
            path = args.output / f"mask-{mask}-variation-{variation}-{policy}.json"
            path.write_text(json.dumps(record, indent=2) + "\n", encoding="utf-8")
    return int(bool(failures))


if __name__ == "__main__":
    raise SystemExit(main())
