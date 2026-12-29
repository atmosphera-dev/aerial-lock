#!/usr/bin/env -S bash
set -euo pipefail

# QML Linter Script — runs Qt6 qmllint with aerial-lock import paths.

export QT_LOGGING_RULES="qt.qmldom.*=false"

# Find qmllint binary
QMLLINT=""
for path in "/usr/lib64/qt6/bin/qmllint" "/usr/lib/qt6/bin/qmllint"; do
    if [ -x "$path" ]; then
        QMLLINT="$path"
        break
    fi
done

if [ -z "$QMLLINT" ] && command -v qmllint &>/dev/null; then
    QMLLINT="qmllint"
fi

if [ -z "$QMLLINT" ]; then
    echo "No 'qmllint' found in standard locations or PATH." >&2
    echo "Install via 'qt6-declarative-tools' or equivalent." >&2
    exit 1
fi

QMLLINT_VERSION=$("$QMLLINT" --version 2>&1 || echo "unknown")
check_expected_version() {
    local actual=$1 expected=$2
    [[ -n "$expected" ]] || return 0
    printf 'CI lint tool: %s (expected %s)\n' "$actual" "$expected"
    [[ "$actual" == "qmllint $expected" ]] && return 0
    echo 'Validate the Qt upgrade and update QMLLINT_EXPECTED_VERSION in the Checks workflow.' >&2
    return 1
}
check_expected_version "$QMLLINT_VERSION" "${QMLLINT_EXPECTED_VERSION:-}"
if [[ ! "$QMLLINT_VERSION" =~ ^qmllint\ [6-9]\. ]]; then
    echo "qmllint version $QMLLINT_VERSION is too old." >&2
    echo "Install Qt 6.6+ qmllint via 'qt6-declarative-tools' or equivalent." >&2
    exit 1
fi

REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
IMPORT_OPTS=(-I "$REPO_ROOT" -I "$REPO_ROOT/settings/lint" -I /usr/lib/qt6/qml/ -I /usr/lib/qt6/qml/Quickshell/)

# A theme outside the checkout can be linted against the installed or staged
# bundle (the directory containing AerialLock/).
add_bundle_import() {
    local root=$1
    [[ -n "$root" ]] || return 0
    if [[ ! -d "$root" ]]; then
        printf 'qmllint: bundle import root does not exist: %s\n' "$root" >&2
        return 2
    fi
    # $(...) would drop a newline at the end of the path.
    local canonical
    if ! IFS= read -r -d '' canonical < <(realpath -z -- "$root"); then
        printf 'qmllint: cannot resolve bundle import root: %s\n' "$root" >&2
        return 2
    fi
    IMPORT_OPTS=(-I "$canonical" "${IMPORT_OPTS[@]}")
}
add_bundle_import "${AERIAL_LOCK_QML_IMPORT_ROOT:-}"

# A find root is a literal pathname, never an option or an expression (even
# names such as -delete, '(' or '!'). Keep filenames NUL-delimited through
# collection so whitespace and newlines remain part of their one operand.
roots=()
[ $# -gt 0 ] || set -- .
for root in "$@"; do
    [[ -e "$root" ]] || { printf 'qmllint: root does not exist: %s\n' "$root" >&2; exit 2; }
    case "$root" in
        .|./*|/*) roots+=("$root") ;;
        *) roots+=("./$root") ;;
    esac
done
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
file_list="$scratch/files"

# QTBUG-147814: Qt 6.12.1 requires a version in the descriptor even for
# re-export-only modules with empty qmltypes. Older Quickshell packages omit
# it; supply Quickshell.Hyprland's declared 0.1 for tooling only. Keep its
# real imports and typeinfo, and leave missing packages to the import gate.
add_hyprland_lint_import() {
    local module=$1 overlay=$2
    [[ -r "$module/qmldir" ]] || return 0
    grep -q '^export ' "$module/qmldir" && return 0
    mkdir -p "$overlay/Quickshell/Hyprland"
    {
        sed "s@^typeinfo @typeinfo $module/@" "$module/qmldir"
        printf '\nexport 0.1\n'
    } > "$overlay/Quickshell/Hyprland/qmldir"
    IMPORT_OPTS=(-I "$overlay" "${IMPORT_OPTS[@]}")
}
if [[ "$QMLLINT_VERSION" == 'qmllint 6.12.1' ]]; then
    add_hyprland_lint_import /usr/lib/qt6/qml/Quickshell/Hyprland "$scratch/imports"
fi
find "${roots[@]}" -name '*.qml' -type f ! -path './.git/*' -print0 | sort -z > "$file_list"
# Out-of-source CMake output is derived, regardless of its chosen directory
# name. This also classifies module copies reached through development links.
is_cmake_output() {
    local directory home
    directory=$(dirname -- "$1")
    while [[ "$directory" == "$REPO_ROOT"/* ]]; do
        if [[ -f "$directory/CMakeCache.txt" && -d "$directory/CMakeFiles" ]]; then
            home=$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "$directory/CMakeCache.txt")
            [[ -z "$home" || "$home" == "$directory" ]] || return 0
        fi
        directory=$(dirname -- "$directory")
    done
    return 1
}
all_files=()
while IFS= read -r -d '' file; do
    # Vendored QML is qualified by its upstream project, not Aerial's source
    # lint. Resolve each candidate so absolute roots and explicit files obey
    # the same ownership boundary as a recursive '.' invocation.
    canonical=$(realpath -- "$file")
    case "$canonical" in
        "$REPO_ROOT"/third_party/*) continue ;;
    esac
    is_cmake_output "$canonical" && continue
    all_files+=("$file")
done < "$file_list"

[ ${#all_files[@]} -eq 0 ] && { echo "No QML files found"; exit 0; }

echo "Linting ${#all_files[@]} QML files..."
ec=0
output=$("$QMLLINT" "${IMPORT_OPTS[@]}" "${all_files[@]}" 2>&1) || ec=$?

has_errors=0

# Check exit code — qmllint may exit non-zero for hard errors.
[ $ec -ne 0 ] && has_errors=1

# Enforce zero warnings, including categories added by newer Qt releases.
if grep -Eq '^(Warning|Error):|Failed to import (QtQuick|Quickshell|MpvQml)([. ]|$)' <<< "$output"; then
    has_errors=1
fi

if [ -n "$output" ]; then
    echo "$output" >&2
fi

# Some Qt versions omit critical diagnostics from their plain output. Ask the
# same analyzer about the same files again, without changing the gate result.
print_json_diagnostics() {
    local diagnostics
    diagnostics=$("$QMLLINT" --json - "${IMPORT_OPTS[@]}" "${all_files[@]}" 2>/dev/null) || true
    python3 -c '
import json
import sys

def text_field(entry, key, default):
    value = entry.get(key, default)
    return value if isinstance(value, str) and value else default

def list_field(entry, key):
    value = entry.get(key, [])
    return value if isinstance(value, list) else []

def diagnostic_position(filename, warning):
    parts = [filename]
    line, column = warning.get("line", 0), warning.get("column", 0)
    if type(line) is int and line > 0:
        parts.append(str(line))
        if type(column) is int and column > 0:
            parts.append(str(column))
    return ":".join(parts)

try:
    report = json.load(sys.stdin)
except ValueError:
    report = {}
if not isinstance(report, dict):
    report = {}
reported = False
for file in list_field(report, "files"):
    if not isinstance(file, dict):
        continue
    filename = text_field(file, "filename", "<unknown file>")
    for warning in list_field(file, "warnings"):
        if not isinstance(warning, dict):
            continue
        severity = text_field(warning, "type", "warning")
        message = text_field(warning, "message", "")
        if severity in ("info", "debug") or not message:
            continue
        identifier = text_field(warning, "id", "unknown")
        position = diagnostic_position(filename, warning)
        print(f"{position}: {severity}: {message} [{identifier}]", file=sys.stderr)
        reported = True
if not reported:
    print("qmllint: failed without naming a problem", file=sys.stderr)
' <<< "$diagnostics"
}
if [ "$ec" -ne 0 ] && ! grep -Eq '^(Warning|Error):' <<< "$output"; then
    print_json_diagnostics || true
fi

if [ $has_errors -eq 1 ]; then
    echo "qmllint: FAILED" >&2
    exit 1
fi

echo "qmllint: clean"
