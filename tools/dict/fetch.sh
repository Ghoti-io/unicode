#!/bin/sh
#
# Fetch the word lists the South-East Asian line-break dictionaries are generated from.
#
# The lists are ICU 78.3's own copies (data/brkitr/dictionaries/), taken from ICU's release and from nowhere else: the
# projects they came from are not trustworthy sources (one project's LICENSE.txt now reads only a redirect to an unrelated
# site, and another's repository is gone), so the release is the pin. The archive is checked against the SHA-512 in
# tools/dict/MANIFEST before anything is read from it, and each file against its own SHA-256 after, so a changed list
# fails here and does not move a table.
#
# They are not committed. What is committed is the generated table (src/break/dict/), and the notices that
# its licences require (THIRD_PARTY_NOTICES.md). Everything lands in third_party/dict/<version>/, which .gitignore excludes.
#
# Usage:  tools/dict/fetch.sh
#
# Copyright 2026 by Corey Pennycuff

set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
version=78.3
dest="$root/third_party/dict/$version"
base="https://github.com/unicode-org/icu/releases/download/release-$version"
manifest="$root/tools/dict/MANIFEST"

mkdir -p "$dest"
tmp=$(mktemp -d "$dest/.fetch.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

have_all=yes
while IFS="	" read -r kind a b c; do
  case "$kind" in
    file) [ -s "$dest/$c" ] && [ "$(sha256sum "$dest/$c" | cut -d' ' -f1)" = "$b" ] || have_all=no ;;
    asset) [ -s "$dest/$a" ] && [ "$(sha256sum "$dest/$a" | cut -d' ' -f1)" = "$b" ] || have_all=no ;;
  esac
done <<EOT
$(grep -v '^#' "$manifest")
EOT
if [ "$have_all" = yes ]; then
  echo "have    ICU $version word lists"
  exit 0
fi

grep -v '^#' "$manifest" | while IFS="	" read -r kind a b c; do
  case "$kind" in
    archive)
      printf 'fetch   %s\n' "$a"
      curl --fail --silent --show-error --location --output "$tmp/$a" "$base/$a"
      if [ "$(sha512sum "$tmp/$a" | cut -d' ' -f1)" != "$b" ]; then
        echo "fetch.sh: $a does not match the SHA-512 in tools/dict/MANIFEST" >&2
        exit 1
      fi
      ;;
    file)
      arch=$(grep '^archive' "$manifest" | cut -f2)
      unzip -p "$tmp/$arch" "$a" > "$tmp/$c"
      if [ "$(sha256sum "$tmp/$c" | cut -d' ' -f1)" != "$b" ]; then
        echo "fetch.sh: $c does not match the SHA-256 in tools/dict/MANIFEST" >&2
        exit 1
      fi
      mv "$tmp/$c" "$dest/$c"
      ;;
    asset)
      printf 'fetch   %s\n' "$a"
      curl --fail --silent --show-error --location --output "$tmp/$a" "$base/$a"
      if [ "$(sha256sum "$tmp/$a" | cut -d' ' -f1)" != "$b" ]; then
        echo "fetch.sh: $a does not match the SHA-256 in tools/dict/MANIFEST" >&2
        exit 1
      fi
      mv "$tmp/$a" "$dest/$a"
      ;;
  esac
done
echo "done    $dest"
