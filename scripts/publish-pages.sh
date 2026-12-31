#!/usr/bin/env bash
# Replaces one independently published directory on gh-pages.
# Usage: scripts/publish-pages.sh <docs|vimgolf> <source-sha>
#
# bench-local-run.sh owns everything else on gh-pages, so a rejected push only
# needs this commit rebuilt on the new tip.
set -euo pipefail

TARGET="$1"
SOURCE_SHA="$2"

cd "$(dirname "$0")/.."
case "$TARGET" in
  docs) DIST="$PWD/web/docs/dist"; TITLE="Update docs site" ;;
  vimgolf) DIST="$PWD/build/vimgolf"; TITLE="Update VimGolf comparison" ;;
  *) echo "Unknown Pages target: $TARGET" >&2; exit 1 ;;
esac
PAGES="$(mktemp -d)"

git fetch --quiet --depth=1 origin gh-pages
git worktree add --quiet --detach "$PAGES" FETCH_HEAD
cd "$PAGES"

for attempt in 1 2 3; do
  if [ "$TARGET" = vimgolf ]; then
    main=$(git ls-remote --exit-code origin refs/heads/main)
    if [ "${main%%[[:space:]]*}" != "$SOURCE_SHA" ]; then
      echo "[publish-$TARGET] main has moved past $SOURCE_SHA, skipping stale comparison"
      exit 0
    fi
  fi
  rm -rf "$TARGET"
  cp -r "$DIST" "$TARGET"
  git add -f "$TARGET"

  if git diff --cached --quiet; then
    echo "[publish-$TARGET] no changes to publish"
    exit 0
  fi

  git -c user.name="github-actions[bot]" \
    -c user.email="41898282+github-actions[bot]@users.noreply.github.com" \
    commit --quiet -m "$TITLE" -m "Source commit: $SOURCE_SHA"

  if git push --quiet origin HEAD:refs/heads/gh-pages; then
    exit 0
  fi

  echo "[publish-$TARGET] push rejected on attempt $attempt; retrying on the new tip"
  git fetch --quiet --depth=1 origin gh-pages
  git reset --quiet --hard FETCH_HEAD
done

echo "[publish-$TARGET] could not push to gh-pages" >&2
exit 1
