import unittest

from agent import verdict


class CompareTest(unittest.TestCase):
    def compare(self, before, *pairs):
        def row(pair):
            return dict(zip(("hud", "mod"), pair))
        return verdict(row(before), [row(p) for p in pairs])

    def test_signed_correction_and_fade(self):
        result = self.compare(("", ""), ("+2", "-1"), ("+2", "+1"), ("+2", "+1"), ("+2", ""))
        self.assertEqual((result["status"], result["delta"]), ("mismatch", -1))

    def test_dropped_sign_and_stale_hud(self):
        for hud in ("3", "-3"):
            result = self.compare(("-3", ""), ("", "-3"), (hud, "-3"), (hud, "-3"))
            self.assertEqual(result["status"], "inconclusive")

    def test_neutral_is_a_measurement(self):
        self.assertEqual(self.compare(("", ""), ("0", "0"), ("0", "0"))["status"], "match")

    def test_disjoint_readings_are_not_a_pair(self):
        result = self.compare(("", ""), ("", "-1"), ("", "-1"), ("+1", ""), ("+1", ""))
        self.assertEqual(result["status"], "inconclusive")


if __name__ == "__main__":
    unittest.main()
