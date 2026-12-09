import argparse
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from fa_sweep import run_data, sequence


class FighterRunTest(unittest.TestCase):
    def test_isolated_catalog_and_stance(self):
        with tempfile.TemporaryDirectory() as tmp:
            args = argparse.Namespace(folder=Path(tmp), character="jin", docs_slug=None,
                                      recipes=None, profile=None)
            with patch("fa_sweep.catalog", return_value=[{"command":"1"}]) as fetch:
                char_id, profile, _ = run_data(args)
                self.assertEqual(char_id, 6)
                fetch.assert_called_once_with("https://tekkendocs.com/t8/jin")
                with self.assertRaises(ValueError):
                    sequence("SNK.4", profile)
                args.character = "victor"
                with self.assertRaisesRegex(ValueError, "different character"):
                    run_data(args)
                fetch.assert_called_once()

    def test_custom_character_profile(self):
        profile = {"stances": {"ABC": [["d", 3], ["f", 4]]}}
        self.assertEqual(sequence("ABC.1+2",profile), [["d",3], ["f",4], ("1+2",3)])
        drag = json.loads((Path(__file__).with_name("profiles")/"dragunov.json").read_text())
        self.assertEqual(sequence("SNK.4", drag)[-1], ("4",3))
        self.assertEqual(sequence("ws1+2",drag)[1], ("",1))
