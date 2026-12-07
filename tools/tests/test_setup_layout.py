#!/usr/bin/env python3
"""Unit tests for setup layout/junction repairs in tools/setup/xc2_setup.py."""

import importlib.util
import pathlib
import shutil
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


def load_setup():
    spec = importlib.util.spec_from_file_location("xc2_setup", ROOT / "tools" / "setup" / "xc2_setup.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class MovedInstallTest(unittest.TestCase):
    """Renaming the install folder leaves exefs/romfs junctions dangling; junction() must relink them."""

    def setUp(self):
        self.setup = load_setup()
        self.dir = pathlib.Path(tempfile.mkdtemp())

        class Reporter:
            dry = False
            def log(self, msg): pass
            def note_progress(self, msg): pass

        self.reporter = Reporter()

    def tearDown(self):
        shutil.rmtree(self.dir, ignore_errors=True)

    @staticmethod
    def make_dump(base):
        base = pathlib.Path(base)
        (base / "dump").mkdir(parents=True)
        (base / "dump" / "main").write_bytes(b"NSO0")
        return base

    @unittest.skipUnless(sys.platform == "win32", "Windows NTFS junctions require cmd mklink")
    def test_junction_is_repaired_after_the_folder_is_renamed(self):
        install = self.make_dump(self.dir / "install")
        self.assertEqual(self.setup.junction(install / "exefs", install / "dump", self.reporter), 0)
        self.assertTrue((install / "exefs" / "main").is_file())

        moved = self.dir / "renamed"
        install.rename(moved)
        self.assertFalse((moved / "exefs" / "main").is_file(), "the junction should be dangling after the rename")

        self.assertEqual(self.setup.junction(moved / "exefs", moved / "dump", self.reporter), 0)
        self.assertTrue((moved / "exefs" / "main").is_file(), "setup must relink, not fail")

    def test_a_real_folder_is_left_alone(self):
        install = self.make_dump(self.dir / "install")
        real = install / "exefs"
        real.mkdir()
        (real / "main").write_bytes(b"hand-placed")
        self.assertEqual(self.setup.junction(real, install / "dump", self.reporter), 0)
        self.assertEqual((real / "main").read_bytes(), b"hand-placed")


class XcdeDefaultsTest(unittest.TestCase):
    def test_embed_write_watch_defaults_stay_off(self):
        spec = importlib.util.spec_from_file_location("xcde_setup", ROOT / "tools" / "setup" / "xcde_setup.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        self.assertNotIn("EDEN_NX2_EMBED_WRITE_WATCH", module.GAME_ENV)
        self.assertNotIn("NXRT_MEMORY_VAMM_WW_RUNS", module.GAME_ENV)
        self.assertEqual(module.GAME_ENV.get("NXRT_MEMORY_VAMM_RETAIN_PAGES"), "1")


if __name__ == "__main__":
    unittest.main()
