#!/usr/bin/env python3
"""Production shell startup failures, with only the native lock boundary faked.

Run through the real Quickshell runner inside the owned VM's Wayland session.
The emergency-integration startup-schema lane separately proves real recovery.
"""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from source_tree import copy_source_tree


class ShellStartup(unittest.TestCase):
    def test_bundle_failure_user_fallback_and_pam_refusal(self):
        source = Path(__file__).resolve().parent.parent
        with tempfile.TemporaryDirectory(prefix="shell-startup-") as directory:
            root = Path(directory)
            for mode in ("malformed-schema", "missing-schema", "corrupt-user", "pam-refusal", "valid"):
                with self.subTest(mode=mode):
                    shell = root / mode / "shell"
                    copy_source_tree(source, shell)
                    # This existing driver injects a synthetic session-lock
                    # endpoint, releases it, and observes the production exit.
                    (shell / "ProductionShell.qml").write_bytes((source / "shell.qml").read_bytes())
                    shutil.copyfile(source / "Tests/lock-release-state-shell.qml", shell / "shell.qml")
                    schema = shell / "Config/settings-schema.json"
                    if mode == "malformed-schema":
                        schema.write_text("{broken schema\n")
                    elif mode == "missing-schema":
                        schema.unlink()
                    config = root / mode / "config/aerial-lock"
                    config.mkdir(parents=True)
                    user_bytes = "{broken user\n" if mode == "corrupt-user" else '{"sources": []}\n'
                    (config / "config.json").write_text(user_bytes)
                    env = dict(os.environ, RELEASE_FIXTURE_MODE="once",
                               AERIAL_LOCK_PAM_SERVICE="aerial-fixture-service-does-not-exist" if mode == "pam-refusal" else "login",
                               XDG_CONFIG_HOME=str(config.parent), XDG_CACHE_HOME=str(root / mode / "cache"))
                    env.pop("AERIAL_LOCK_ENGAGEMENT_SOCKET", None)
                    result = subprocess.run(["bash", str(source / "Scripts/aerial-lock-run"),
                        "--shell-dir", str(shell), "--plugin-root", str(source / "native/qt-plugins")],
                        env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=15)
                    broken = mode in ("malformed-schema", "missing-schema")
                    self.assertEqual(result.returncode, 72 if broken else 0, result.stdout)
                    self.assertNotIn("TypeError:", result.stdout)
                    self.assertNotIn("Binding loop", result.stdout)
                    self.assertEqual((config / "config.json").read_text(), user_bytes)
                    if broken:
                        self.assertIn("Bundle configuration failed validation", result.stdout)
                        self.assertIn("locker running -> exiting reason=exit-code-72", result.stdout)
                        self.assertNotIn("RELEASE_FIXTURE unlocked=", result.stdout)
                    elif mode == "pam-refusal":
                        self.assertIn("refusing to lock", result.stdout)
                        self.assertNotIn("RELEASE_FIXTURE unlocked=", result.stdout)
                    else:
                        self.assertEqual(result.stdout.count("RELEASE_FIXTURE unlocked=1"), 1, result.stdout)
                        self.assertIn("locker running -> exiting reason=exit-code-0", result.stdout)


if __name__ == "__main__":
    unittest.main()
