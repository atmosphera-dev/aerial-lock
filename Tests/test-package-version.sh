#!/usr/bin/env bash
set -euo pipefail

check_package_version_install() (
    local source=$1 build_settings=$2 stage
    local -a options
    mapfile -t options < "$source/build/native-config"
    stage=$(mktemp -d "${TMPDIR:?}/package-version.XXXXXXXX")
    trap 'rm -rf -- "$stage"' EXIT

    local datadir
    for option in "${options[@]}"; do
        if [[ $option == DATADIR=* ]]; then datadir=${option#DATADIR=}; fi
    done
    [[ $datadir == /* ]]
    make -C "$source" install "${options[@]}" "BUILD_SETTINGS=$build_settings" "DESTDIR=$stage/versioned" VERSION=9.9.9test
    printf '%s\n' 9.9.9test | cmp - "$stage/versioned$datadir/VERSION"
    [[ $(stat -c '%a' "$stage/versioned$datadir/VERSION") == 644 ]]

    env -u VERSION make -C "$source" install "${options[@]}" "BUILD_SETTINGS=$build_settings" "DESTDIR=$stage/unversioned"
    [[ ! -e "$stage/unversioned$datadir/VERSION" ]]

    env -u VERSION make -C "$source" install "${options[@]}" "BUILD_SETTINGS=$build_settings" "DESTDIR=$stage/versioned"
    [[ ! -e "$stage/versioned$datadir/VERSION" ]]

    make -C "$source" install "${options[@]}" "BUILD_SETTINGS=$build_settings" "DESTDIR=$stage/versioned" VERSION=9.9.9test
    make -C "$source" uninstall "${options[@]}" "BUILD_SETTINGS=$build_settings" "DESTDIR=$stage/versioned"
    [[ ! -e "$stage/versioned$datadir/VERSION" ]]
)

check_package_version_install "$@"
