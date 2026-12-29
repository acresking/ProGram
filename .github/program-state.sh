#!/bin/bash
# Keeps the compiled files (out/) between runs, so a build only compiles what changed.
#   program-state.sh save SRC FILE      packs SRC/out into FILE
#   program-state.sh restore SRC FILE   unpacks it and restores the source file times
# out/ holds the API credentials in plain text and artifacts of a public repository can be
# downloaded by anyone, so the archive is encrypted. The key comes from STATE_KEY.
set -eo pipefail
: "${STATE_KEY:?}"
here=$(cd "$(dirname "$0")" && pwd)
mode=$1 src=$2 file=$3
py=$(command -v python3 || command -v python)
crypt() { openssl enc -aes-256-ctr -pbkdf2 -iter 200000 -md sha256 -pass env:STATE_KEY "$@"; }

if [ "$mode" = save ]; then
  [ -d "$src/out" ] || { echo "Nothing was built."; exit 1; }
  "$py" "$here/program-times.py" save "$src" "$src/out/.source-times.json"
  # posix: the default format cuts the times to whole seconds.
  if command -v zstd > /dev/null; then
    tar --format=posix -C "$src" -cf - out | zstd -T0 -3 -q | crypt -out "$file"
  else
    tar --format=posix -C "$src" -cf - out | gzip -1 | crypt -out "$file"
  fi
  ls -l "$file"
elif [ "$mode" = restore ]; then
  # The first bytes tell which packer was used (28b52ffd is zstd).
  magic=$( (crypt -d -in "$file" 2> /dev/null || true) | head -c 4 | od -An -tx1 | tr -d ' \n') || true
  case "$magic" in
    28b52ffd) unpack=(zstd -dcq) ;;
    1f8b*) unpack=(gzip -dc) ;;
    *) echo "The saved build cannot be opened."; exit 1 ;;
  esac
  rm -rf "$src/out"
  if ! { crypt -d -in "$file" | "${unpack[@]}" | tar -C "$src" -xf -; } ||
     ! "$py" "$here/program-times.py" restore "$src" "$src/out/.source-times.json"; then
    rm -rf "$src/out"
    echo "The saved build is damaged."; exit 1
  fi
else
  echo "save or restore"; exit 2
fi
