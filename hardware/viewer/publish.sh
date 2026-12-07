#!/bin/sh
# Copies docs/viewer to the gh-pages branch, which GitHub Pages serves at
# https://evilgenius79.github.io/Esp32-WiFi-source-locator/
# Run hardware/build.sh first, and commit, so docs/viewer is up to date.
set -e
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
git fetch -q origin gh-pages
git worktree add -q --detach "$tmp" origin/gh-pages
cp docs/viewer/index.html docs/viewer/model.json docs/viewer/poster.jpg "$tmp"/
touch "$tmp/.nojekyll"
if git -C "$tmp" status --porcelain | grep -q .; then
  git -C "$tmp" add -A
  git -C "$tmp" commit -q -m "Update the 3D viewer from $(git rev-parse --short HEAD)"
  git -C "$tmp" push -q origin HEAD:gh-pages
  echo "Viewer published."
else
  echo "Viewer already up to date."
fi
git worktree remove --force "$tmp"
