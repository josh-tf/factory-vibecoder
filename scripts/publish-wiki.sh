#!/usr/bin/env bash
# Puts docs/wiki on GitHub's wiki, with the pictures it uses beside it (links to a private repo's files don't load there).
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
git clone -q "$(git remote get-url origin | sed 's/\.git$//').wiki.git" "$work"
cp docs/wiki/*.md "$work/"
mkdir -p "$work/images"
grep -oh 'main/docs/media/[^)]*' docs/wiki/*.md | sort -u | sed 's|main/||' | xargs -I{} cp {} "$work/images/"
sed -i 's|https://raw.githubusercontent.com/josh-tf/factory-vibecoder/main/docs/media/|images/|g' "$work"/*.md
cd "$work"
git add -A
git diff --cached --quiet && { echo "wiki: nothing new"; exit; }
git commit -qm "docs: update the wiki"
git push -q
echo "wiki: pushed $(git rev-parse --short HEAD)"
