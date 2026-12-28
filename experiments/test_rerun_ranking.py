import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location("rerun_ranking", Path(__file__).with_name("rerun-ranking.py"))
ranking = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ranking)


class RankingTests(unittest.TestCase):
    def test_tau_handles_ties_and_missing_values(self):
        self.assertEqual(ranking.kendall([1, 2, 2, None], [1, 3, 2, 4]),
                         {"tau_b": 2 / (6 ** 0.5), "pairs": 3})
        self.assertIsNone(ranking.kendall([1, 1], [1, 2])["tau_b"])

    def test_archives_have_complete_reference_and_baseline(self):
        for mask in range(8):
            with self.subTest(mask=mask):
                archive = ranking.load_archive(mask)
                self.assertEqual(len(archive["reference"]), 13)
                self.assertEqual(len(archive["opportunist"]), 13)

    def test_failed_candidate_is_a_shortlist_miss(self):
        archive = ranking.load_archive(0)
        rows = [dict(archive["opportunist"][i]) for i in range(13)]
        target = sorted(archive["reference"], key=lambda i: -archive["reference"][i]["score"])[0]
        rows[target] = {"variation": target, "strategy": "opportunist", "error": "failed"}
        result = ranking.summarize(rows, archive)
        self.assertEqual(result["top8_recovered"], 2)
        self.assertEqual(result["fitness"]["pairs"], 12)
        self.assertEqual(result["errors"], [{"variation": target, "error": "failed"}])

    def test_comparison_tolerates_only_small_numeric_changes(self):
        self.assertTrue(ranking.equivalent({"value": [1.0, None]}, {"value": [1.0 + 1e-12, None]}))
        self.assertFalse(ranking.equivalent({"value": [1.0]}, {"value": [1.01]}))


if __name__ == "__main__":
    unittest.main()
