#!/bin/sh
#
# Fetch RFC 3454 (stringprep), whose tables SASLprep is generated from, and
# RFC 4013 (SASLprep), into third_party/rfc/. Neither is committed; the
# tables made from the first are.
#
# Usage:  tools/rfc/fetch.sh
#
# Copyright 2026 by Corey Pennycuff

set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
dest="$root/third_party/rfc"

mkdir -p "$dest"

fetch() {
  if [ ! -s "$dest/$1" ]; then
    printf 'fetch   %s\n' "$1"
    curl --fail --silent --show-error --location \
        --output "$dest/$1.partial" "https://www.rfc-editor.org/rfc/$1"
    mv "$dest/$1.partial" "$dest/$1"
  fi
  printf '%s  %s\n' "$2" "$dest/$1" | sha256sum --check --quiet
}

fetch rfc3454.txt eb722fa698fb7e8823b835d9fd263e4cdb8f1c7b0d234edf7f0e3bd2ccbb2c79
fetch rfc4013.txt 63daa764693815ae8544728099d17a1c46e96b5818f2a399b3ec475ea153a991

printf 'The RFCs are in %s\n' "$dest"
