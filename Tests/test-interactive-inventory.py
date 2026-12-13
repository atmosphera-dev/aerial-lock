#!/usr/bin/env python3
"""Check the root test build's real inventory and the inventory check itself."""
from pathlib import Path
import sys
import unittest

from interactive_inventory import UNIT_TESTS, check_unit_inventory, interactive_inventory


class InventoryContract(unittest.TestCase):
    def test_exact_units_in_any_order(self):
        check_unit_inventory(reversed(UNIT_TESTS))

    def test_missing_extra_and_duplicate_are_rejected(self):
        for names in ((), UNIT_TESTS[:-1], (*UNIT_TESTS, "interactive.controls"),
                      (*UNIT_TESTS, "interactive.perf"),
                      (*UNIT_TESTS, "interactive.playground-calibration"),
                      (*UNIT_TESTS, UNIT_TESTS[0])):
            with self.subTest(names=names), self.assertRaises(AssertionError):
                check_unit_inventory(names)

    def test_configured_root_inventory(self):
        check_unit_inventory(interactive_inventory(BUILD))


if __name__ == "__main__":
    BUILD = Path(sys.argv.pop(1)).resolve(strict=True)
    unittest.main()
