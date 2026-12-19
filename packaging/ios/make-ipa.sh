#!/bin/bash
# Packs an unsigned AURORA.app (iPadOS, device build) into an .ipa.
# The .ipa is NOT signed: it cannot be installed as it is. A signing tool
# (Xcode, or a sideloading tool with the developer's own Apple ID) must sign
# it first. See docs/BUILD_IPADOS.md.
# SPDX-License-Identifier: AGPL-3.0-only
#
# Usage: make-ipa.sh <AURORA.app> <version> <output dir>

set -euo pipefail

if [ "$#" -ne 3 ]; then
    echo "usage: $0 <AURORA.app> <version> <output dir>" >&2
    exit 2
fi

app="$1"; version="$2"; out_dir="$3"
[ -d "$app" ] || { echo "make-ipa: app bundle not found: $app" >&2; exit 1; }

mkdir -p "$out_dir"
out_dir="$(cd "$out_dir" && pwd)"
staging="$out_dir/ipa-staging"
ipa="$out_dir/AURORA-$version-iPadOS-unsigned.ipa"

rm -rf "$staging" "$ipa"
mkdir -p "$staging/Payload"
ditto "$app" "$staging/Payload/AURORA.app"
(cd "$staging" && ditto -c -k --sequesterRsrc --keepParent Payload "$ipa")
rm -rf "$staging"
echo "make-ipa: wrote $ipa"
