#!/usr/bin/env bash
set -e
script_dir="$(cd -- "$(dirname -- "$0")" && pwd)"
if ! command -v python3 >/dev/null 2>&1; then
    printf '%s\n' 'Python 3.10 or later is required.' >&2
    exit 1
fi
exec python3 "$script_dir/converter.py" "$@"
