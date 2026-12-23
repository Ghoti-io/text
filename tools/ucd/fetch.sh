#!/bin/sh
#
# Fetch the file of the Unicode Character Database that check-nfc-oracle makes
# its questions from: which characters there are, which are marks, and what
# they decompose to. Nothing of the library is generated from it; what it knows
# about Unicode comes from ghoti.io-unicode.
#
# The file is not committed. The version is read from tools/ucd/UCD_VERSION,
# and the file lands in third_party/ucd/<version>/, which .gitignore excludes.
#
# Usage:  tools/ucd/fetch.sh [version]
#
# Copyright 2026 by Corey Pennycuff

set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
version=${1:-$(cat "$root/tools/ucd/UCD_VERSION")}
dest="$root/third_party/ucd/$version"
name=UnicodeData.txt

mkdir -p "$dest"
if [ -s "$dest/$name" ]; then
	printf 'have    %s\n' "$name"
else
	printf 'fetch   %s\n' "$name"
	# --fail so that an HTML error page never lands on disk looking like data.
	curl --fail --silent --show-error --location \
		--output "$dest/$name.partial" \
		"https://www.unicode.org/Public/$version/ucd/$name"
	mv "$dest/$name.partial" "$dest/$name"
fi

printf '\nUCD %s is in %s\n' "$version" "$dest"
