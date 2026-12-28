import json
import os
import subprocess
import time
from pathlib import Path

root = Path(__file__).parent
library = Path(os.environ["LOCALAPPDATA"]) / "Durandal" / "EconomyTool" / "economies"
for mask in [6, 7]:
    path = root / f"ranking-features-{mask}.json"
    data = json.loads(path.read_text()) if path.exists() else {"rows": [], "wall_seconds": 0, "feature_mask": mask}
    started = time.perf_counter()
    previous_seconds = data["wall_seconds"]
    for candidate in range(13):
        for strategy in ["greedy", "lookahead", "opportunist", "hybrid", "milestone_hybrid", "prestige_cycles"]:
            if any(r["variation"] == candidate and r["strategy"] == strategy for r in data["rows"]):
                continue
            env = dict(os.environ, PICK_ID=str(candidate), PICK_STRATEGY=strategy)
            output = root / "ranking-recovery-current.json"
            if output.exists():
                output.unlink()
            task_started = time.perf_counter()
            process = subprocess.run(
                [str(root / "ranking-pilot.exe"), str(library), str(output), str(mask)],
                env=env, capture_output=True, text=True,
            )
            if output.exists():
                data["rows"].extend(json.loads(output.read_text())["rows"])
            if process.returncode:
                data["rows"].append({
                    "variation": candidate, "strategy": strategy,
                    "error": f"Native process crash, exit {process.returncode}",
                    "seconds": time.perf_counter() - task_started,
                })
                if strategy == "prestige_cycles":
                    data["rows"].append({
                        "variation": candidate, "strategy": "reference",
                        "error": "Reference unavailable: native process crash",
                    })
            data["wall_seconds"] = previous_seconds + time.perf_counter() - started
            path.write_text(json.dumps(data, indent=2))
            print(mask, candidate, strategy, "exit", process.returncode, flush=True)
