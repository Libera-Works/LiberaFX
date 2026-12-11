#!/usr/bin/env bash
# Read-only repository preflight for LIBERA FX reviews.
set -euo pipefail

if ! git rev-parse --show-toplevel >/dev/null 2>&1; then
  echo "ERROR: current directory is not inside a Git repository." >&2
  exit 2
fi

echo "=== Repository ==="
git rev-parse --show-toplevel
echo
echo "=== Branch and working tree ==="
git status --short --branch
echo
echo "=== HEAD ==="
git log -1 --format='%H%n%h %s%n%ci'
echo
echo "=== Recent commits ==="
git log -8 --oneline --decorate
echo
echo "=== Top-level files ==="
find . -maxdepth 1 -mindepth 1 -printf '%f\n' | sort
echo
echo "=== Diff summary (working tree) ==="
git diff --stat
echo
echo "=== Diff summary (staged) ==="
git diff --cached --stat
