#!/bin/bash
# Packs AURORA.app into a disk image: AURORA.app, an Applications shortcut,
# LICENSE.txt, THIRD_PARTY_LICENSES.md and SOURCE.txt.
# Called by the CMake target `aurora_macos_dmg` (packaging/CMakeLists.txt).
# SPDX-License-Identifier: AGPL-3.0-only
#
# The app is signed ad hoc only ("-"): Apple Silicon refuses unsigned code,
# but an ad-hoc signature is not a Developer ID, so Gatekeeper still warns.
#
# Usage: make-dmg.sh <AURORA.app> <version> <repo root> <SOURCE.txt> <output dir>

set -euo pipefail

if [ "$#" -ne 5 ]; then
    echo "usage: $0 <AURORA.app> <version> <repo root> <SOURCE.txt> <output dir>" >&2
    exit 2
fi

app="$1"; version="$2"; repo="$3"; source_info="$4"; out_dir="$5"

[ -d "$app" ] || { echo "make-dmg: app bundle not found: $app" >&2; exit 1; }
[ -f "$source_info" ] || { echo "make-dmg: SOURCE.txt not found: $source_info" >&2; exit 1; }

staging="$out_dir/dmg-staging"
dmg="$out_dir/AURORA-$version-macOS-arm64.dmg"

rm -rf "$staging" "$dmg"
mkdir -p "$staging"

ditto "$app" "$staging/AURORA.app"
codesign --force --deep --sign - "$staging/AURORA.app"
codesign --verify --deep --strict "$staging/AURORA.app"

ln -s /Applications "$staging/Applications"
cp "$repo/LICENSE" "$staging/LICENSE.txt"
cp "$repo/docs/THIRD_PARTY_LICENSES.md" "$staging/THIRD_PARTY_LICENSES.md"
cp "$source_info" "$staging/SOURCE.txt"

hdiutil create -volname "AURORA $version" -srcfolder "$staging" -fs HFS+ -format UDZO -ov "$dmg"
rm -rf "$staging"
echo "make-dmg: wrote $dmg"
