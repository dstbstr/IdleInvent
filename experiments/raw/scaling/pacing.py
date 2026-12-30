"""python pacing.py exe out.jsonl workers seeds [case,...]: opening costs and pacing for representative designs."""
import json, math, re, subprocess, sys, time, concurrent.futures as cf
CASES = {
 "short": dict(goal=1e9, play_minutes=5),
 "hour": dict(goal=1e15, play_minutes=60),
 "long": dict(goal=1e60, play_minutes=600),
 "long30": dict(goal=1e30, play_minutes=600),
 "long20": dict(goal=1e60, play_minutes=600, generators=20, clicking=25, milestones=75, waiting=25),
 "noprestige": dict(goal=1e60, play_minutes=600, prestige=0),
 "chain": dict(goal=1e9, play_minutes=5, template="revolution_chain"),
 "chainlong": dict(goal=1e60, play_minutes=600, template="revolution_chain"),
 "ten": dict(goal=1e60, play_minutes=600, generators=10),
 "hour60": dict(goal=1e60, play_minutes=60),
 "hour60x20": dict(goal=1e60, play_minutes=60, generators=20),
 "small": dict(goal=1e4, play_minutes=600),
 "reach": dict(goal=1e60, play_minutes=600, objective="reach_balance"),
}
def ev(e, **v):
    return eval(e.replace("^", "**"), {"log": math.log, "sqrt": math.sqrt}, v)
def run(exe, name, seed, workers, search=60):
    d = {"objective": "most_balance", "candidates": 1, "search_seconds": search, "max_actions": 100000, "workers": workers} | CASES[name]
    q = {"jsonrpc": "2.0", "id": 1, "method": "design.run", "params": {"design": d, "settings": {"seed": seed, "optimizer_seconds": 30}, "save": False}}
    t = time.time()
    p = subprocess.run([exe], input=json.dumps(q) + "\n", capture_output=True, text=True)
    r = json.loads(p.stdout.strip().splitlines()[-1])
    row = {"case": name, "seed": seed, "wall": round(time.time() - t, 1)}
    if "error" in r: return row | {"error": r["error"]["message"]}
    r = r["result"]
    row |= {"evaluated": r["evaluated"], "rejected": r["rejected"], "last": r["last_rejection"][:80], "screen_s": r["diagnostics"]["screening"]["worker_seconds"] / max(1, r["diagnostics"]["screening"]["completed"])}
    if not r["candidates"]: return row
    c = r["candidates"][0]
    row["costs"] = [ev(next(iter(g["costs"].values())), x=0) for g in c["generators"]]
    row["owned"] = [g["owned"] for g in c["generators"]]
    m = re.search(r"\* (\d+\.\d{20})$", next(iter(c["generators"][0]["costs"].values())))
    row["factor"] = float(m[1]) if m else 1
    row |= {k: c.get(k) for k in ("score", "action_count", "prestige_level", "elapsed_seconds", "click_upgrades")}
    row["metrics"] = {k: v["value"] for k, v in c["metrics"].items()}
    row["penalties"] = {k: v["penalty"] for k, v in c["metrics"].items()}
    row["prestige"] = c.get("prestige"); row["candidate"] = c
    return row
if __name__ == "__main__":
    exe, out, workers, seeds = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
    names = sys.argv[5].split(",") if len(sys.argv) > 5 else list(CASES)
    with cf.ThreadPoolExecutor(max(1, 28 // workers)) as pool, open(out, "a") as f:
        for x in cf.as_completed([pool.submit(run, exe, n, s, workers) for n in names for s in range(11, seeds + 11)]):
            r = x.result(); f.write(json.dumps(r) + "\n"); f.flush()
            if "costs" not in r: print(r, flush=True); continue
            m = r["metrics"]
            print(f"{r['case']:10} s{r['seed']} score={r['score']:.2f} first={r['costs'][0]:.1e} last={r['costs'][-1]:.1e} factor={r['factor']:.1e} acts={r['action_count']} resets={r['prestige_level']} maxwait={m.get('maximum_wait') or 0:.0f} rate={m.get('purchase_rate') or 0:.1f} phase={m.get('progression_phase') or 0:.0f} ev={r['evaluated']} rej={r['rejected']} {r['screen_s']:.2f}s wall={r['wall']}", flush=True)
