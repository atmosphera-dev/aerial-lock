"""Consumer-visible InterActive CTest inventory contracts."""
import json
import subprocess


UNIT_TESTS = (
    "interactive.appearance",
    "interactive.color-edit-state",
    "interactive.color-plane-surface",
    "interactive.trace",
)


def interactive_inventory(build):
    """Query generated CTest registration without executing any test."""
    result = subprocess.run(["ctest", "--test-dir", str(build), "--show-only=json-v1"],
                            capture_output=True, text=True, check=True, timeout=30)
    return sorted(test["name"] for test in json.loads(result.stdout)["tests"]
                  if test["name"].startswith("interactive."))


def check_unit_inventory(names):
    """Require exactly the four downstream units, including no duplicates."""
    actual = sorted(names)
    assert actual == list(UNIT_TESTS), f"expected {list(UNIT_TESTS)}, got {actual}"
