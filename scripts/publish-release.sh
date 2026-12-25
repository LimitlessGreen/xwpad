#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Usage: publish-release.sh VERSION
# Signs the draft release that the release workflow created and publishes it. From then on, installed copies of xwpad offer
# this version. Needs minisign, gh and the secret key (XWPAD_SIGN_KEY, default ~/.minisign/xwpad.key), which belongs neither
# in the repository nor on GitHub: only then does the signature protect users if somebody takes over the GitHub account.
set -euo pipefail
cd "$(dirname "$(realpath "$0")")/.."

version=${1:?Usage: publish-release.sh VERSION}
tag=v$version
key=${XWPAD_SIGN_KEY:-$HOME/.minisign/xwpad.key}
[ -r "$key" ] || { echo "The secret key $key is missing" >&2; exit 1; }
if [ "$(gh release view "$tag" --json isDraft --jq .isDraft)" != true ]; then
  echo "$tag is not a draft" >&2
  exit 1
fi

dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
gh release download "$tag" --dir "$dir"
rm -f "$dir/SHA256SUMS.minisig" # from an earlier attempt
(cd "$dir" && sha256sum --check --strict --quiet SHA256SUMS)
# What xwpad-update looks for (apps/update)
for name in "xwpad_$version-1_amd64.deb" "xwpad-$version-1.x86_64.rpm" "xwpad-$version-1-x86_64.pkg.tar.zst" \
  "xwpad-$version-setup.exe" "xwpad-$version-source.tar.gz"; do
  { [ -f "$dir/$name" ] && cut -d' ' -f3- "$dir/SHA256SUMS" | grep -qxF "$name"; } || { echo "$name is missing in the release" >&2; exit 1; }
done

ls -l "$dir"
read -rp "Sign and publish xwpad $version for all users? [y/N] " answer
[ "$answer" = y ] || exit 1
minisign -S -s "$key" -m "$dir/SHA256SUMS" -t "xwpad $version"
minisign -V -p packaging/update-key.pub -m "$dir/SHA256SUMS"
gh release upload "$tag" "$dir/SHA256SUMS.minisig" --clobber
gh release edit "$tag" --draft=false --latest
