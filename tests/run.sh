#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
python3 -B -m unittest discover -s tests
work=$(mktemp -d)
trap 'unlink "$work/ring" 2>/dev/null || true; rmdir "$work"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -O3 src/native/test.c -o "$work/ring"
timeout 20 "$work/ring" "$work/test.sock"
