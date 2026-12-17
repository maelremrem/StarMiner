#!/usr/bin/env bash
set -euo pipefail

[[ "$(git rev-parse HEAD)" == "$GITHUB_SHA" ]]
git fetch --tags origin
[[ "$(python3 tools/release_version.py "$TAG")" == "$TAG" ]]
sha256sum -c esp-miner.bin.sha256
files=(esp-miner.bin esp-miner.bin.sha256)

if git rev-parse --verify --quiet "refs/tags/$TAG" >/dev/null; then
  [[ "$(git rev-parse "refs/tags/$TAG^{commit}")" == "$GITHUB_SHA" ]]
else
  gh api "repos/$GH_REPO/git/refs" --method POST -f ref="refs/tags/$TAG" -f sha="$GITHUB_SHA" --jq .ref
fi

state=$(gh release view "$TAG" --json isDraft,isPrerelease 2>/dev/null || true)
if [[ -n "$state" ]]; then
  [[ "$(jq -r .isPrerelease <<< "$state")" == false ]]
  if [[ "$(jq -r .isDraft <<< "$state")" == false ]]; then
    existing=$(mktemp -d)
    trap 'rm -rf "$existing"' EXIT
    gh release download "$TAG" --dir "$existing" --pattern esp-miner.bin --pattern esp-miner.bin.sha256
    (cd "$existing" && sha256sum -c esp-miner.bin.sha256)
    echo "$TAG is already published for this commit." >> "$GITHUB_STEP_SUMMARY"
    exit 0
  fi
else
  gh release create "$TAG" --verify-tag --draft --generate-notes --title "StarMiner 12V $TAG"
fi

gh release upload "$TAG" "${files[@]}" --clobber
published=$(gh release list --exclude-drafts --exclude-pre-releases --limit 1000 --json tagName --jq '.[].tagName')
highest=$(printf '%s\n' "$TAG" "$published" | grep -E '^v(0|[1-9][0-9]{0,5})(\.(0|[1-9][0-9]{0,5})){2}$' | sort -V | tail -1)
latest=false
[[ "$TAG" != "$highest" ]] || latest=true
gh release edit "$TAG" --draft=false --latest="$latest"

printf 'Published [%s](https://github.com/%s/releases/tag/%s)\n' "$TAG" "$GH_REPO" "$TAG" >> "$GITHUB_STEP_SUMMARY"
