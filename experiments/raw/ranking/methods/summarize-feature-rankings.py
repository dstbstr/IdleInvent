import itertools
import json
import math
from pathlib import Path

ROOT = Path(__file__).parent
METRICS = [
    "purchase_wait", "streak_length", "completion_time", "optimization_gain",
    "final_wait", "accelerating_stretches", "maximum_wait", "progression_phase",
    "prestige_count", "prestige_cycle", "purchase_rate", "forced_wait",
    "strategic_wait", "opening_click_share", "later_click_share",
]


def tau(a, b):
    values = [(x, y) for x, y in zip(a, b) if x is not None and y is not None]
    concordant = discordant = tied_a = tied_b = 0
    for (x, y), (u, v) in itertools.combinations(values, 2):
        sx, sy = (x > u) - (x < u), (y > v) - (y < v)
        concordant += sx * sy > 0
        discordant += sx * sy < 0
        tied_a += sx == 0 and sy != 0
        tied_b += sy == 0 and sx != 0
    denominator = math.sqrt(
        (concordant + discordant + tied_a) * (concordant + discordant + tied_b)
    )
    return {
        "tau_b": (concordant - discordant) / denominator if denominator else None,
        "candidates": len(values),
        "concordant": concordant,
        "discordant": discordant,
        "tied_strategy_only": tied_a,
        "tied_reference_only": tied_b,
    }


summaries = []
for mask in [1, 2, 4, 3, 5, 6, 7]:
    path = ROOT / f"ranking-features-{mask}.json"
    if not path.exists():
        continue
    data = json.loads(path.read_text())
    rows = data["rows"]
    reference = {
        r["variation"]: r for r in rows
        if r["strategy"] == "reference" and "score" in r
    }
    top = sorted(reference, key=lambda i: (-reference[i]["score"], i))[:3]
    output = {
        "feature_mask": mask,
        "configuration": "+".join(
            name for bit, name in [(1, "Milestones"), (2, "Prestige"), (4, "Clicking")]
            if mask & bit
        ),
        "wall_seconds": data["wall_seconds"],
        "records": len(rows),
        "reference_scored": len(reference),
        "reference_top3": [{"variation": i, "score": reference[i]["score"]} for i in top],
        "strategies": [],
        "errors": [r for r in rows if "error" in r],
    }
    for strategy in dict.fromkeys(r["strategy"] for r in rows):
        runs = [r for r in rows if r["strategy"] == strategy]
        scored = [r for r in runs if "score" in r and r["variation"] in reference]
        ids = [r["variation"] for r in scored]
        ranked = sorted(scored, key=lambda r: (-r["score"], r["variation"]))
        result = {
            "strategy": strategy,
            "seconds": sum(r.get("seconds", 0) for r in runs),
            "scored": sum("score" in r for r in runs),
            "fitness": tau([r["score"] for r in scored], [reference[i]["score"] for i in ids]),
            "top3_recovered": len(set(r["variation"] for r in ranked[:3]) & set(top)),
            "top8_recovered": len(set(r["variation"] for r in ranked[:8]) & set(top)),
            "attributes": {},
        }
        for index, name in enumerate(METRICS):
            result["attributes"][name] = {
                kind: tau(
                    [r["measurements"][index][kind] for r in scored],
                    [reference[i]["measurements"][index][kind] for i in ids],
                )
                for kind in ["value", "penalty"]
            }
        result["forced_seconds"] = tau(
            [r.get("forced_seconds") for r in scored],
            [reference[i].get("forced_seconds") for i in ids],
        )
        output["strategies"].append(result)
    summaries.append(output)
    print(output["configuration"], "wall", round(output["wall_seconds"], 2),
          "records", len(rows), "reference", len(reference), "errors", len(output["errors"]))
    for s in output["strategies"]:
        print(s["strategy"], round(s["seconds"], 3),
              "tau", s["fitness"]["tau_b"], "scored", s["scored"],
              "top3/8", s["top3_recovered"], s["top8_recovered"])

(ROOT / "feature-ranking-summary.json").write_text(json.dumps(summaries, indent=2))
