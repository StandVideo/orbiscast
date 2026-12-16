#!/usr/bin/env bash
set -euo pipefail

root=${1:-.}
failed=0

if [[ ! -f "$root/AGENTS.md" || -L "$root/AGENTS.md" ]]; then
  printf 'FAIL: expected a regular root AGENTS.md\n' >&2
  failed=1
fi

while IFS= read -r -d '' path; do
  path=${path#./}
  case "$path" in
    AGENTS.md) continue ;;
  esac
  case "${path##*/}" in
    AGENTS.md|AGENTS.override.md|CLAUDE.md|GEMINI.md|.cursorrules|.windsurfrules|.clinerules)
      printf 'FAIL: competing agent instructions: %s\n' "$path" >&2
      failed=1 ;;
  esac
done < <(
  CDPATH='' cd -- "$root" && find . \
    \( -type d \( -name .git -o -name build -o -name .scratch \) -prune \) -o \
    \( -type f -o -type l \) -print0
)

exit "$failed"
