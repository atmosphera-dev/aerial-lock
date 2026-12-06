#!/usr/bin/env bash
set -euo pipefail

# The signed v0.1.0 tag points to this commit. Verify the release archive
# before building so a moved tag cannot change the contents of the image.
revision=b41f91801c2d5988e535eeefe2b06b74000d223a
sha256=aa3066540f3f614ff95c12d47daf2adb6a6292865d0a254317da4cf4ac958f42
work=$(mktemp -d "${TMPDIR:?Set a disk-backed TMPDIR}/glassqml.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
cd "$work"
curl --fail --location --retry 3 --max-time 120 \
    https://codeload.github.com/alexindigo/glassqml/tar.gz/refs/tags/v0.1.0 -o source.tar.gz
printf '%s  source.tar.gz\n' "$sha256" | sha256sum --check
gzip -dc source.tar.gz > source.tar
test "$(git get-tar-commit-id < source.tar)" = "$revision"
tar -xf source.tar --strip-components=1
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build --parallel 2
cmake --install build
# The installed plugin embeds QML. qmllint needs the same sources on disk.
install -Dm644 -t /usr/lib/qt6/qml/GlassQml/qml qml/*.qml
