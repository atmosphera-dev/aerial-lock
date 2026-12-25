#!/usr/bin/env python3
"""The driver's locker configuration leaves no expected file missing."""
import importlib.util
import json
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest

spec = importlib.util.spec_from_file_location("remediation_driver", Path(__file__).with_name("remediation-driver.py"))
driver = importlib.util.module_from_spec(spec)
spec.loader.exec_module(driver)


class DriverConfig(unittest.TestCase):
    def test_labels_override_is_supplied_on_every_leg(self):
        with tempfile.TemporaryDirectory(prefix="aerial-driver-config-") as directory:
            root = Path(directory)
            (root / "remediation-moving.mp4").touch()
            session = driver.Session.__new__(driver.Session)
            session.output, session.owned = root / "output", SimpleNamespace(paths={"media": root})
            config = session.output / "config/aerial-lock"
            for media in (False, True, True):
                session.config(media=media)
                # ConfigStore warns about a missing, empty or non-object file.
                self.assertEqual(json.loads((config / "i18n/en.json").read_text()), {})
                self.assertEqual(len(json.loads((config / "config.json").read_text())["sources"]), int(media))


if __name__ == "__main__":
    unittest.main()
