#!/usr/bin/env python3
"""The setup keeps an existing xc2_boot.exe only when it still matches the runtime it was linked against.

A release upgrade replaces runtime/xc2_rt.dll and keeps the exe (step_link_package), but the exe carries the lifted
game code: pairing a new runtime with an exe from an older release is a mixed build, and on the 0.2.1 video a player
reported exactly that - rendering faults that went away after a fresh build.
"""

import importlib.util
import json
import pathlib
import tempfile
import time
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


def load_setup():
    spec = importlib.util.spec_from_file_location("xc2_setup", ROOT / "tools" / "setup" / "xc2_setup.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class LinkStampTest(unittest.TestCase):
    def setUp(self):
        self.setup = load_setup()
        self.dir = pathlib.Path(tempfile.mkdtemp())
        self.dll = self.dir / "xc2_rt.dll"
        self.dll.write_bytes(b"x" * 128)
        self.stamp = self.dir / "link-stamp.json"

    def test_missing_stamp_means_relink(self):
        """An install from before the stamp existed has no proof, so it relinks once."""
        self.assertFalse(self.setup.link_stamp_matches(self.stamp, self.setup.runtime_signature(self.dll)))

    def test_matching_stamp_keeps_the_exe(self):
        sig = self.setup.runtime_signature(self.dll)
        self.stamp.write_text(json.dumps(sig), encoding="utf-8")
        self.assertTrue(self.setup.link_stamp_matches(self.stamp, sig))

    def test_replaced_runtime_forces_relink(self):
        sig = self.setup.runtime_signature(self.dll)
        self.stamp.write_text(json.dumps(sig), encoding="utf-8")
        time.sleep(1.1)                      # the file system stamps mtimes to the second on some volumes
        self.dll.write_bytes(b"y" * 256)     # what an upgrade does: new runtime, same exe
        self.assertFalse(self.setup.link_stamp_matches(self.stamp, self.setup.runtime_signature(self.dll)))

    def test_install_signature_prefers_the_package_copy(self):
        runtime = self.dir / "runtime"
        runtime.mkdir()
        (runtime / "xc2_rt.dll").write_bytes(b"z" * 64)
        self.assertEqual(self.setup.install_runtime_signature(self.dir)["size"], 64)

    def test_install_signature_falls_back_to_the_one_beside_the_exe(self):
        self.assertEqual(self.setup.install_runtime_signature(self.dir)["size"], 128)

    def test_install_without_a_runtime_has_no_signature(self):
        empty = pathlib.Path(tempfile.mkdtemp())
        self.assertIsNone(self.setup.install_runtime_signature(empty))

    def test_missing_runtime_is_not_a_signature(self):
        self.assertIsNone(self.setup.runtime_signature(self.dir / "nope.dll"))
        self.assertFalse(self.setup.link_stamp_matches(self.stamp, None))

    def test_link_writes_objects_rsp_as_utf8_for_non_ascii_paths(self):
        """Regression for #154: CJK characters and a full-width dash in the install path must not raise UnicodeEncodeError."""
        base = self.dir / "测试—路径"
        repo = base / "app"
        install = base
        (repo / "xc2" / "src").mkdir(parents=True)
        (repo / "xc2" / "src" / "xc2_stub.cpp").write_text("int main() { return 0; }\n", encoding="utf-8")
        (repo / "runtime").mkdir(parents=True)
        rtlib = repo / "runtime" / "xc2_rt.lib"
        rtlib.write_bytes(b"lib")
        (repo / "runtime" / "xc2_rt.dll").write_bytes(b"dll")

        src = install / "build" / "lift" / "main" / "c_0001.cpp"
        src.parent.mkdir(parents=True)
        src.write_text("// stub\n", encoding="utf-8")
        obj = install / "build" / "obj-zig" / "main" / "c_0001.o"
        obj.parent.mkdir(parents=True)
        obj.write_bytes(b"obj")

        ran = []

        class FakeRunner:
            dry = False
            def step(self, name): return 0.0
            def log(self, msg): pass
            def note_progress(self, msg, pct=None): pass
            def run(self, argv):
                ran.append(argv)
                return 0
            def end_step(self, name, started, ok, note=""):
                return ok

        ok = self.setup.step_link_package(FakeRunner(), repo, install, base / "zig.exe", rtlib, jobs=1)
        self.assertTrue(ok)
        rsp = install / "build" / "obj-zig" / "objects.rsp"
        self.assertTrue(rsp.is_file())
        content = rsp.read_text(encoding="utf-8")
        self.assertIn(str(obj), content)
        self.assertEqual(len(ran), 1)


if __name__ == "__main__":
    unittest.main()
