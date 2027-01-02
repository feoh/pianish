#!/usr/bin/env bash
set -euo pipefail

for file in "$@"; do
    # Rack 2 can save a .vcv as either plain JSON or a zstd-compressed tar.
    if [[ "$file" == *.vcv ]] && zstd -qt -- "$file" 2>/dev/null; then
        tar -xOf "$file" ./patch.json | jq -e . >/dev/null
    else
        jq -e . "$file" >/dev/null
    fi
done
