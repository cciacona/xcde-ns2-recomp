#!/usr/bin/env python3
"""Unit tests for config/upstreams.json and tools/setup/sync_upstreams.py."""
import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "setup"))
import sync_upstreams  # noqa: E402


class SyncUpstreamsTests(unittest.TestCase):
    def test_config_upstreams_schema_valid(self):
        data = sync_upstreams.load_config()
        self.assertEqual(data["fork"], "cciacona/xcde-ns2-recomp")
        names = [u["name"] for u in data["upstreams"]]
        for expected in ("upstream", "kar-upstream", "xc2-upstream", "duck-xc2-upstream", "n2den-upstream"):
            self.assertIn(expected, names)
        for u in data["upstreams"]:
            self.assertTrue(u["url"].startswith("https://github.com/"))
            self.assertGreaterEqual(len(u["synced_commit"]), 7)

    def test_save_and_reload_round_trip(self):
        data = sync_upstreams.load_config()
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "upstreams.json"
            sync_upstreams.save_config(data, p)
            loaded = json.loads(p.read_text(encoding="utf-8"))
            self.assertEqual(loaded, data)


if __name__ == "__main__":
    unittest.main()
