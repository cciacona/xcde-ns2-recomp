# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for tools/report.py diagnostic zip packaging."""

from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[2]
REPORT_PY = ROOT / "tools" / "report.py"


class ReportPackagingTests(unittest.TestCase):
    def test_from_log_packages_runtime_nvnhle_and_config_files(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "xcde.exe").write_bytes(b"stub")
            (root / "nxrt.ini").write_text("[nvnhle]\nupscaler = console\n", encoding="utf-8")
            (root / "launch.env").write_text("NXRT_MEMORY_VAMM_RETAIN_PAGES=1\n", encoding="utf-8")
            (root / "controls.ini").write_text("[audio]\ndevice = default\n", encoding="utf-8")
            (root / "build.json").write_text('{"commit":"abc123"}\n', encoding="utf-8")
            (root / "xcde_crash.txt").write_text("LIKELY CAUSE: test crash\n", encoding="utf-8")

            eden_dir = root / "user" / "log"
            eden_dir.mkdir(parents=True)
            (eden_dir / "eden_log.txt").write_text(
                "info: device initialized\nwarning: test shader stall\ntail line\n",
                encoding="utf-8",
            )

            log = root / "nxrt.log"
            log.write_text(
                "gfx: device ready: test GPU\nVUID-VkImageViewCreateInfo-None-01234 sample\n",
                encoding="utf-8",
            )

            subprocess.run(
                [sys.executable, str(REPORT_PY), "--root", str(root), "--from-log", str(log)],
                check=True,
                capture_output=True,
                text=True,
            )

            zips = list((root / "work" / "reports").glob("report-*.zip"))
            self.assertEqual(len(zips), 1)
            with zipfile.ZipFile(zips[0], "r") as zf:
                names = set(zf.namelist())
                for expected in (
                    "README.txt",
                    "run.log",
                    "vuids.txt",
                    "features.txt",
                    "device-lost.txt",
                    "environment.txt",
                    "eden_log.txt",
                    "nvnhle.txt",
                    "launch.env",
                    "controls.ini",
                    "build.json",
                    "xcde_crash.txt",
                ):
                    self.assertIn(expected, names)
                nvnhle = zf.read("nvnhle.txt").decode("utf-8")
                self.assertIn("device initialized", nvnhle)
                self.assertIn("warning: test shader stall", nvnhle)
                vuids = zf.read("vuids.txt").decode("utf-8")
                self.assertIn("VUID-VkImageViewCreateInfo-None-01234", vuids)

    def test_from_log_handles_missing_optional_files(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            log = root / "only.log"
            log.write_text("boot ok\n", encoding="utf-8")

            subprocess.run(
                [sys.executable, str(REPORT_PY), "--root", str(root), "--from-log", str(log)],
                check=True,
                capture_output=True,
                text=True,
            )

            zips = list((root / "work" / "reports").glob("report-*.zip"))
            self.assertEqual(len(zips), 1)
            with zipfile.ZipFile(zips[0], "r") as zf:
                names = set(zf.namelist())
                self.assertIn("nvnhle.txt", names)
                self.assertNotIn("eden_log.txt", names)
                self.assertIn("(nothing in this run)", zf.read("nvnhle.txt").decode("utf-8"))


if __name__ == "__main__":
    unittest.main()
