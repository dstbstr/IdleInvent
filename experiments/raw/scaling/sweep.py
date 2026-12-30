"""python sweep.py EconomyHeadless.exe results.jsonl: fault-tolerant scaling experiment. Rerun to resume; finished trials in results.jsonl are skipped."""
import json, subprocess, sys, threading, time, concurrent.futures as cf
from pathlib import Path

EXE = Path(sys.argv[1])
RESULTS = Path(sys.argv[2])
WORKERS = 8
lock = threading.Lock()

BASE = {"objective": "most_balance", "goal": 1e60, "play_minutes": 600, "generators": 20, "clicking": 25,
        "prestige": 50, "milestones": 75, "waiting": 25, "progression_consistency": 50, "candidates": 1,
        "diversity": 0.1, "search_seconds": 60, "target_match": 0.85, "max_actions": 100000, "workers": 1}

FACTORS = {
    "generators": [10, 40],
    "clicking": [0, 75],
    "prestige": [0, 100],
    "milestones": [0],
    "waiting": [0, 100],
    "progression_consistency": [0, 100],
    "play_minutes": [60, 3000],
    "goal": [1e30],
    "objective": ["reach_balance"],
    "candidates": [3],
}


def trials():
    # One baseline screening per size (every variant rejected or not), for the direct cost-versus-size curve.
    for n in (10, 20, 40, 80, 160):
        for extras in (True, False):
            design = BASE | {"generators": n, "search_seconds": 900}
            if not extras:
                design |= {"clicking": 0, "prestige": 0}
            yield f"sim:N={n}:extras={int(extras)}", "sim", design, 1
    for seed in (1, 2, 3):
        yield f"search:baseline:seed={seed}", "search", dict(BASE), seed
        for factor, levels in FACTORS.items():
            for level in levels:
                yield f"search:{factor}={level}:seed={seed}", "search", BASE | {factor: level}, seed
        # The slowest simulations again with a longer search.
        for factor, level in (("generators", 20), ("generators", 40), ("play_minutes", 3000)):
            yield (f"search:{factor}={level},search_seconds=300:seed={seed}", "search",
                   BASE | {factor: level, "search_seconds": 300}, seed)
        for diversity in (0, 0.5):
            yield (f"search:candidates=3,diversity={diversity}:seed={seed}", "search",
                   BASE | {"candidates": 3, "diversity": diversity}, seed)


def run(key, kind, design, seed):
    settings = {"seed": seed, "workers": 1, "optimizer_seconds": 120}
    if kind == "sim":
        settings |= {"optimizer_seconds": 0.001, "max_passes": 1, "starts": 1, "variations": 1}
    request = {"jsonrpc": "2.0", "id": 1, "method": "design.run",
               "params": {"design": design, "settings": settings, "save": False}}
    record = {"key": key, "kind": kind, "seed": seed, "design": design}
    started = time.time()
    try:
        done = subprocess.run([str(EXE)], input=json.dumps(request) + "\n", capture_output=True, text=True,
                              timeout=1200)
        record |= {"wall": round(time.time() - started, 2), "exit": done.returncode}
        response = json.loads(done.stdout.strip().splitlines()[-1])
        if "error" in response:
            record["error"] = response["error"].get("message")
        else:
            result = response["result"]
            d = result["diagnostics"]
            for name in ("stop", "evaluated", "rejected", "last_rejection"):
                record[name] = result.get(name)
            record["diagnostics"] = d
            record["candidates"] = [{"score": c.get("score"), "actions": c.get("action_count"),
                                     "elapsed": c.get("elapsed_seconds"), "clicks": c.get("click_upgrades"),
                                     "resets": c.get("prestige_level"),
                                     "metrics": {k: v.get("value") for k, v in (c.get("metrics") or {}).items()},
                                     "owned_tiers": sum(1 for g in c.get("generators", []) if g.get("owned"))}
                                    for c in result.get("candidates", [])]
        if done.returncode:
            record["stderr"] = done.stderr[-2000:]
    except subprocess.TimeoutExpired:
        record |= {"wall": round(time.time() - started, 2), "timeout": True}
    except Exception as error:
        record |= {"wall": round(time.time() - started, 2), "failure": repr(error)}
    with lock:
        with RESULTS.open("a", encoding="utf-8") as out:
            out.write(json.dumps(record) + "\n")
    return record


def completed():
    keys = set()
    if RESULTS.exists():
        for line in RESULTS.read_text(encoding="utf-8").splitlines():
            try:
                keys.add(json.loads(line)["key"])
            except (ValueError, KeyError):
                pass
    return keys


if __name__ == "__main__":
    done = completed()
    pending = [t for t in trials() if t[0] not in done]
    print(f"{len(done)} done, {len(pending)} to run", flush=True)
    with cf.ThreadPoolExecutor(WORKERS) as pool:
        futures = [pool.submit(run, *t) for t in pending]
        for i, future in enumerate(cf.as_completed(futures), 1):
            r = future.result()
            best = max((c["score"] for c in r.get("candidates", [])), default=None)
            status = "TIMEOUT" if r.get("timeout") else r.get("failure") or r.get("error") or r.get("stop")
            print(f"[{i}/{len(pending)}] {r['key']} wall={r['wall']}s exit={r.get('exit')} score={best} {status}", flush=True)
    print("ALL DONE", flush=True)
