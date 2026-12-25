#!/usr/bin/env bash
# Usage: scripts/golf-fetch.sh [dir]
#
# Refreshes <dir>/challenges.json (VimGolf's titles and best scores) and
# downloads the start and goal text of every challenge not yet in
# <dir>/challenges/. Input for vimfy_golf.
set -euo pipefail

dir="${1:-${XDG_CACHE_HOME:-$HOME/.cache}/vimficiency-golf}"
host="https://www.vimgolf.com"

mkdir -p "$dir/challenges"
curl -fsS --retry 3 -o "$dir/challenges.json.tmp" "$host/challenges.json"
mv "$dir/challenges.json.tmp" "$dir/challenges.json"

# Only well-formed ids reach a file path or a URL.
ids=$(grep -oE '"id"[[:space:]]*:[[:space:]]*"[0-9a-z]{24}"' "$dir/challenges.json" \
  | grep -oE '[0-9a-z]{24}' || true)
if [[ -z "$ids" ]]; then
  echo "golf-fetch: no challenge ids in $dir/challenges.json" >&2
  exit 1
fi

listed=0
fetched=0
failed=0
for id in $ids; do
  listed=$((listed + 1))
  file="$dir/challenges/$id.json"
  [[ -s "$file" ]] && continue
  if curl -fsS --retry 3 -o "$file.tmp" "$host/challenges/$id.json"; then
    mv "$file.tmp" "$file"
    fetched=$((fetched + 1))
  else
    rm -f "$file.tmp"
    failed=$((failed + 1))
  fi
done

echo "golf-fetch: $listed listed, $fetched fetched, $failed failed" >&2
