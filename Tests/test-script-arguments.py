#!/usr/bin/env python3
"""User operands must reach tools as data, including expression-looking names."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

source = Path(sys.argv.pop(1)).resolve(strict=True)


class LiteralArguments(unittest.TestCase):
    def test_lint_covers_project_not_vendor(self):
        with tempfile.TemporaryDirectory(prefix="aerial-lint-owner-") as d:
            root = Path(d)
            script = root / "Scripts/dev/qmllint.sh"
            script.parent.mkdir(parents=True)
            shutil.copy2(source / "Scripts/dev/qmllint.sh", script)
            (root / "Owned.qml").write_text("import QtQuick\nItem {}\n")
            vendor = root / "third_party/library/Broken.qml"
            vendor.parent.mkdir(parents=True)
            vendor.write_text("this is not QML\n")
            derived = root / "custom output/qml/InterActive/Broken.qml"
            derived.parent.mkdir(parents=True)
            derived.write_text("this is generated vendor QML\n")
            output = root / "custom output"
            (output / "CMakeFiles").mkdir()
            (output / "CMakeCache.txt").write_text("CMAKE_HOME_DIRECTORY:INTERNAL=" + str(vendor.parent) + "\n")
            (root / "settings").mkdir()
            (root / "settings/interactive").symlink_to(output, target_is_directory=True)
            for operand in (".", str(root), "third_party", str(vendor), str(derived), str(root / "settings/interactive/qml/InterActive/Broken.qml")):
                with self.subTest(operand=operand):
                    result = subprocess.run(["bash", str(script), operand], cwd=root,
                                            capture_output=True, text=True, timeout=20)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertIn("Linting 1 QML files" if operand in (".", str(root))
                                  else "No QML files found", result.stdout)
            # Project-owned diagnostics must still fail the gate.
            (root / "Owned.qml").write_text("import QtQuick\nItem { unknownProperty: 1 }\n")
            result = subprocess.run(["bash", str(script), "."], cwd=root,
                                    capture_output=True, text=True, timeout=20)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("unknownProperty", result.stderr)

    def test_lint_roots_are_literal(self):
        for name in ("-delete", "-exec", "(", "!", "space dir", "line\nbreak", "-one.qml"):
            with self.subTest(name=name), tempfile.TemporaryDirectory(prefix="aerial-args-") as d:
                root = Path(d)
                operand = root / name
                if name.endswith(".qml"):
                    qml = operand
                else:
                    operand.mkdir()
                    qml = operand / "Fixture.qml"
                qml.write_text("import QtQuick\nItem {}\n")
                sentinel = root / "keep"
                sentinel.write_text("must survive")
                result = subprocess.run(["bash", str(source / "Scripts/dev/qmllint.sh"), name],
                                        cwd=root, capture_output=True, text=True, timeout=20)
                self.assertTrue(sentinel.exists(), result.stderr)
                self.assertTrue(qml.exists(), result.stderr)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn("Linting 1 QML files", result.stdout)

    def test_missing_lint_root_is_an_error(self):
        with tempfile.TemporaryDirectory(prefix="aerial-args-") as d:
            result = subprocess.run(["bash", str(source / "Scripts/dev/qmllint.sh"), "-missing"],
                                    cwd=d, capture_output=True, text=True, timeout=20)
            self.assertEqual(result.returncode, 2, result.stdout + result.stderr)

    def test_lint_reports_expected_tool_version_mismatch(self):
        env = dict(os.environ, QMLLINT_EXPECTED_VERSION="0.0.0")
        result = subprocess.run(["bash", str(source / "Scripts/dev/qmllint.sh"), "-missing"],
                                env=env, capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("(expected 0.0.0)", result.stdout)
        self.assertIn("QMLLINT_EXPECTED_VERSION", result.stderr)

    def test_lint_resolves_external_bundle_import(self):
        with tempfile.TemporaryDirectory(prefix="aerial-lint-bundle-") as d:
            root = Path(d)
            bundle = root / "a staged bundle"
            module = bundle / "AerialLock/BundleFixture"
            module.mkdir(parents=True)
            (module / "qmldir").write_text("module AerialLock.BundleFixture\nMarker 1.0 Marker.qml\n")
            (module / "Marker.qml").write_text("import QtQuick\nItem {}\n")
            theme = root / "user config/themes/Custom.qml"
            theme.parent.mkdir(parents=True)
            theme.write_text("import AerialLock.BundleFixture\nMarker {}\n")
            command = ["bash", str(source / "Scripts/dev/qmllint.sh"), str(theme)]
            env = dict(os.environ)
            env.pop("AERIAL_LOCK_QML_IMPORT_ROOT", None)
            without = subprocess.run(command, cwd=root, env=env, capture_output=True, text=True, timeout=20)
            self.assertNotEqual(without.returncode, 0)
            self.assertIn("AerialLock.BundleFixture", without.stderr)
            env["AERIAL_LOCK_QML_IMPORT_ROOT"] = str(bundle)
            found = subprocess.run(command, cwd=root, env=env, capture_output=True, text=True, timeout=20)
            self.assertEqual(found.returncode, 0, found.stdout + found.stderr)
            env["AERIAL_LOCK_QML_IMPORT_ROOT"] = str(bundle / "missing")
            missing = subprocess.run(command, cwd=root, env=env, capture_output=True, text=True, timeout=20)
            self.assertEqual(missing.returncode, 2, missing.stdout + missing.stderr)
            self.assertIn("bundle import root does not exist", missing.stderr)

    @unittest.skipUnless(Path("/usr/lib/qt6/qml/Quickshell/Hyprland/qmldir").is_file(),
                         "needs the installed Arch Quickshell Hyprland module")
    def test_lint_checks_types_forwarded_by_quickshell_hyprland(self):
        with tempfile.TemporaryDirectory(prefix="aerial-lint-hyprland-") as d:
            fixture = Path(d) / "Consumer.qml"
            qml = """import QtQuick
import Quickshell.Hyprland
Item { readonly property string outputName: Hyprland.focusedMonitor.name }
"""
            command = ["bash", str(source / "Scripts/dev/qmllint.sh"), str(fixture)]
            fixture.write_text(qml)
            result = subprocess.run(command, capture_output=True, text=True, timeout=20)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            fixture.write_text(qml.replace(".name", ".unknownAerialProperty"))
            result = subprocess.run(command, capture_output=True, text=True, timeout=20)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("unknownAerialProperty", result.stderr)

    def test_fetch_url_cannot_supply_curl_options(self):
        with tempfile.TemporaryDirectory(prefix="aerial-args-") as d:
            root = Path(d)
            manifest = root / "private-manifest.json"
            manifest.write_text('{"assets": []}')
            options = root / "options.json"
            options.write_text(f'url = "{manifest.as_uri()}"\n')
            config = root / "config/aerial-lock"
            config.mkdir(parents=True)
            (config / "config.json").write_text(json.dumps({"preferredResolution": 1080,
                "sources": [{"type": "community", "name": "Fixture", "source": "--config=" + str(options)}]}))
            env = dict(os.environ, XDG_CONFIG_HOME=str(root / "config"), XDG_CACHE_HOME=str(root / "cache"))
            result = subprocess.run(["sh", str(source / "Scripts/aerial-lock-fetch")], env=env,
                                    capture_output=True, text=True, timeout=20)
            self.assertNotEqual(result.returncode, 0)
            self.assertFalse((root / "cache/aerial-lock/Fixture/entries.json").exists(),
                             "URL operand was executed as curl --config, reading the private fixture")

    def test_nested_output_count_is_not_an_expression(self):
        with tempfile.TemporaryDirectory(prefix="aerial-args-") as d:
            root = Path(d)
            for tool in ("niri", "ghostty"):
                stub = root / tool
                stub.write_text("#!/bin/sh\nexit 0\n")
                stub.chmod(0o700)
            env = dict(os.environ, PATH=str(root) + os.pathsep + os.environ["PATH"])
            for count in ("1+0", "0", "-1", "x[$(false)]"):
                result = subprocess.run(["bash", str(source / "Scripts/dev/nested.sh"),
                                         "niri", "--outputs", count], env=env,
                                        capture_output=True, text=True, timeout=10)
                self.assertEqual(result.returncode, 2, count + result.stdout + result.stderr)


unittest.main()
