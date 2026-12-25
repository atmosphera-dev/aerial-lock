#!/usr/bin/env python3
"""Configured wrapper peers are literal identities, independent of runtime PATH."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

source = Path(sys.argv.pop(1)).resolve(strict=True)


class InstalledWrappers(unittest.TestCase):
    def render(self, root, wrapper, peer):
        output = root / Path(wrapper).name
        result = subprocess.run([
            "cmake", "-DSOURCE=" + str(source / wrapper), "-DOUTPUT=" + str(output),
            "-DPEER=" + str(peer), "-P", str(source / "Scripts/render-installed-wrapper.cmake")],
            capture_output=True, text=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return output

    def stub(self, path):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("#!" + sys.executable + "\nimport json,os,sys\nfrom pathlib import Path\n"
                        "Path(os.environ['RECEIPT']).write_text(json.dumps([sys.argv[0], sys.argv[1:]]))\n"
                        "sys.exit(int(os.environ.get('PEER_EXIT', '0')))\n")
        path.chmod(0o700)

    def test_installed_peer_identity_and_literal_arguments(self):
        with tempfile.TemporaryDirectory(prefix="aerial-wrappers-") as directory:
            root = Path(directory)
            receipt = root / "receipt.json"
            conflict = root / "path"
            conflict.mkdir()
            literal = ["space arg", "'quote\"", "$(touch sentinel)", "; false", "*", "", "line\nbreak"]
            for wrapper, name, args, received in (
                    ("aerial-lock", "aerial-lock-supervisor", literal, literal),
                    ("Scripts/aerial-lock-fetch", "aerialctl", ["--limit", "007"], ["fetch", "--wait", "--limit", "007"])):
                peer = root / "peer's directory with spaces $literal;" / name
                self.stub(peer)
                self.stub(conflict / name)
                rendered = self.render(root, wrapper, peer)
                for path in (str(root / "absent"), str(conflict)):
                    for status in (0, 7):
                        env = dict(os.environ, PATH=path, RECEIPT=str(receipt), PEER_EXIT=str(status))
                        result = subprocess.run(["/bin/sh", str(rendered), *args], cwd=root, env=env,
                                                capture_output=True, text=True, timeout=10)
                        self.assertEqual(result.returncode, status, result.stderr)
                        self.assertEqual(json.loads(receipt.read_text()), [str(peer), received])
                        self.assertFalse((root / "sentinel").exists())
                peer.unlink()
                receipt.unlink()
                result = subprocess.run(["/bin/sh", str(rendered)],
                                        env=dict(os.environ, PATH=str(conflict), RECEIPT=str(receipt)),
                                        capture_output=True, text=True, timeout=10)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse(receipt.exists(), "missing installed peer fell back to PATH")
                if name == "aerialctl":
                    self.assertEqual(result.returncode, 1)
                    self.assertIn("aerialctl is not installed or is not in PATH", result.stderr)

    def test_locker_ignores_inherited_qt_frame_settings(self):
        with tempfile.TemporaryDirectory(prefix="aerial-runner-") as directory:
            root = Path(directory)
            receipt = root / "receipt.json"
            for name in ("ConnectionGuard", "SurfaceInput"):
                plugin = root / f"plugins/generic/libAerialLock{name}.so"
                plugin.parent.mkdir(parents=True, exist_ok=True)
                plugin.touch()
            # Without the timeout only OpenGL has bounded frame waits, so the
            # two settings belong together.
            expected = {"QT_WAYLAND_FRAME_CALLBACK_TIMEOUT": "-1", "QSG_RHI_BACKEND": "opengl"}
            qs = root / "bin/qs"
            qs.parent.mkdir()
            qs.write_text("#!" + sys.executable + "\nimport json,os\nfrom pathlib import Path\n"
                          f"Path({str(receipt)!r}).write_text(json.dumps({{k: os.environ.get(k) for k in {list(expected)!r}}}))\n")
            qs.chmod(0o700)
            for inherited in ({}, {"QT_WAYLAND_FRAME_CALLBACK_TIMEOUT": "100", "QSG_RHI_BACKEND": "vulkan"}):
                env = {k: v for k, v in os.environ.items() if k not in expected}
                env.update(inherited, PATH=str(qs.parent) + os.pathsep + os.environ["PATH"], XDG_RUNTIME_DIR=str(root))
                result = subprocess.run(["bash", str(source / "Scripts/aerial-lock-run"), "--shell-dir", str(root),
                                         "--plugin-root", str(root / "plugins")],
                                        env=env, capture_output=True, text=True, timeout=10)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(json.loads(receipt.read_text()), expected)
                receipt.unlink()

    def test_source_fetch_compatibility(self):
        with tempfile.TemporaryDirectory(prefix="aerial-fetch-wrapper-") as directory:
            root = Path(directory)
            receipt = root / "receipt.json"
            self.stub(root / "aerialctl")
            env = dict(os.environ, PATH=str(root) + os.pathsep + os.environ["PATH"], RECEIPT=str(receipt))
            rendered = self.render(root, "Scripts/aerial-lock-fetch", root / "aerialctl")
            for args, status, expected in (([], 0, "0"), (["--limit", "12"], 0, "12"),
                                          (["--limit", "1", "--limit", "2"], 0, "2"),
                                          (["--help"], 0, None), (["--limit"], 2, None),
                                          (["--limit", "$(false)"], 2, None), (["--unknown"], 2, None)):
                for wrapper in (source / "Scripts/aerial-lock-fetch", rendered):
                    receipt.unlink(missing_ok=True)
                    result = subprocess.run(["/bin/sh", str(wrapper), *args],
                                            env=env, capture_output=True, text=True, timeout=10)
                    self.assertEqual(result.returncode, status, result.stderr)
                    if expected is None:
                        self.assertFalse(receipt.exists())
                        self.assertIn("usage: aerial-lock-fetch", result.stderr)
                    else:
                        self.assertEqual(json.loads(receipt.read_text())[1], ["fetch", "--wait", "--limit", expected])

    def test_make_packaging_uses_bindir_not_destdir(self):
        with tempfile.TemporaryDirectory(prefix="aerial-wrapper-install-") as directory:
            root = Path(directory)
            tree = root / "source"
            for name in ("Makefile", "aerial-lock", "Scripts/aerial-lock-fetch", "Scripts/render-installed-wrapper.cmake"):
                destination = tree / name
                destination.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(source / name, destination)
            bindir = root / "configured peer's bin"
            receipt = root / "receipt.json"
            for name in ("aerial-lock-supervisor", "aerialctl"):
                self.stub(bindir / name)
            stage = root / "staging only"
            result = subprocess.run(["make", "-C", str(tree), "installed-wrappers",
                                     "BINDIR=" + str(bindir), "DESTDIR=" + str(stage)],
                                    capture_output=True, text=True, timeout=20)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for wrapper, peer, arguments in (("aerial-lock", "aerial-lock-supervisor", []),
                                              ("aerial-lock-fetch", "aerialctl", ["fetch", "--wait", "--limit", "0"])):
                rendered = tree / "build" / wrapper
                self.assertNotIn(str(stage), rendered.read_text())
                result = subprocess.run(["/bin/sh", str(rendered)],
                                        env=dict(os.environ, PATH=str(root / "absent"), RECEIPT=str(receipt)),
                                        capture_output=True, text=True, timeout=10)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(json.loads(receipt.read_text()), [str(bindir / peer), arguments])


if __name__ == "__main__":
    unittest.main()
