#!/usr/bin/env python3
"""The checked-in Harness descriptor names the methods the test harness defines."""
from pathlib import Path
import re
import unittest

source = Path(__file__).resolve().parent.parent


def qml_type(declared):
    """A C++ parameter or return type, as (descriptor name, is a pointer)."""
    pointer = "*" in declared
    name = re.sub(r"\bconst\b|[&*]", "", declared).strip()
    return {"void": "", "qreal": "double", "SettingsController": "Aerial::Settings::SettingsController"}.get(name, name), pointer


def defined_methods(text):
    """Every callable signature, with one more for each defaulted argument."""
    body = text[text.index("class QuickHarness"):]
    body = body[:body.index("\n};\n")]
    methods = set()
    for returned, name, arguments in re.findall(r"Q_INVOKABLE\s+([\w:<>]+(?:\s*\*|\s)\s*)(\w+)\(([^)]*)\)", body):
        parameters, required = [], 0
        for argument in filter(None, (part.strip() for part in arguments.split(","))):
            declaration, _, default = argument.partition("=")
            parameters.append(qml_type(re.fullmatch(r"(.*?[\s*&])\w+", declaration.strip()).group(1)))
            required += not default
        for count in range(required, len(parameters) + 1):
            methods.add((name, qml_type(returned), tuple(parameters[:count])))
    return methods


def described_methods(text):
    methods = set()
    for line in re.findall(r"^\s*Method \{(.*)\}\s*$", text, re.M):
        head, *parameters = re.split(r"Parameter \{", line)

        def field(part, key):
            found = re.search(key + r': "?([\w:]+)"?', part)
            return found.group(1) if found else ""
        methods.add((field(head, "name"), (field(head, "type"), "isPointer: true" in head),
                     tuple((field(part, "type"), "isPointer: true" in part) for part in parameters)))
    return methods


class HarnessDescriptor(unittest.TestCase):
    def test_defaulted_arguments_add_signatures(self):
        text = "class QuickHarness {\n    Q_INVOKABLE void tray(bool on, const QString &name = {}) {}\n};\n"
        self.assertEqual(defined_methods(text), {("tray", ("", False), (("bool", False),)),
                                                 ("tray", ("", False), (("bool", False), ("QString", False)))})

    def test_descriptor_matches_the_harness(self):
        defined = defined_methods((source / "settings/tests/quick.cpp").read_text())
        described = described_methods((source / "AerialLock/SettingsTest/settings-test.qmltypes").read_text())
        self.assertGreater(len(defined), 30)
        self.assertEqual(sorted(defined - described), [], "missing from the descriptor")
        self.assertEqual(sorted(described - defined), [], "no longer defined by the harness")


if __name__ == "__main__":
    unittest.main()
