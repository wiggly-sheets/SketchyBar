#!/usr/bin/env bash
# Prepare a release: bump the changelog, stamp the version into the source,
# test, build, verify, commit and tag. The target never pushes. The person who
# runs it decides when to push.
#
# Usage: scripts/release.sh X.Y.Z
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

VERSION="${1:-}"
APP_NAME="${APP_NAME:-SketchyBar}"
REMOTE="${REMOTE:-origin}"
CHANGELOG="CHANGELOG.md"
VERSION_SOURCE="src/sketchybar.c"
VERSION_RE='^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z.-]+)?$'

die() {
	echo "error: $*" >&2
	exit 1
}

[[ -n "$VERSION" ]] || die "usage: scripts/release.sh X.Y.Z"
[[ "$VERSION" =~ $VERSION_RE ]] || die "the version \"$VERSION\" is not X.Y.Z with an optional prerelease suffix"
[[ -z "$(git status --porcelain)" ]] || {
	git status --short
	die "the working tree is dirty. Commit or stash your changes first."
}
if git rev-parse -q --verify "refs/tags/v$VERSION" >/dev/null; then
	die "the tag v$VERSION already exists."
fi

# The tag must land on the default branch. The branch is read from the remote
# HEAD, with main and master as the fallback.
branch="$(git symbolic-ref --quiet --short "refs/remotes/$REMOTE/HEAD" 2>/dev/null || true)"
branch="${branch#"$REMOTE"/}"
if [[ -z "$branch" ]]; then
	for candidate in main master; do
		if git rev-parse -q --verify "refs/remotes/$REMOTE/$candidate" >/dev/null; then
			branch="$candidate"
			break
		fi
	done
fi
[[ -n "$branch" ]] || die "the default branch is unknown; run git fetch $REMOTE first"
git rev-parse -q --verify "refs/remotes/$REMOTE/$branch" >/dev/null ||
	die "$REMOTE/$branch is not in this checkout; run git fetch $REMOTE first"
current="$(git symbolic-ref --quiet --short HEAD || true)"
[[ "$current" == "$branch" ]] ||
	die "the release must be cut from $branch, not ${current:-a detached HEAD}."

# The bump and the version stamp are the only changes the release makes to the
# repository. A failure before the commit restores them, so a stopped release
# leaves no half-bump.
./scripts/changelog.sh bump "$VERSION"

core="${VERSION%%-*}"
IFS=. read -r major minor patch <<<"$core"
sed -i '' -E "s/^#define MAJOR .*/#define MAJOR $major/" "$VERSION_SOURCE"
sed -i '' -E "s/^#define MINOR .*/#define MINOR $minor/" "$VERSION_SOURCE"
sed -i '' -E "s/^#define PATCH .*/#define PATCH $patch/" "$VERSION_SOURCE"

bumped=("$CHANGELOG" "$VERSION_SOURCE")
committed=0
restore() {
	local status=$?
	if [[ "$status" -ne 0 && "$committed" -eq 0 ]]; then
		git checkout -- "${bumped[@]}" 2>/dev/null || true
		echo "The changelog bump and version stamp were restored." >&2
	fi
}
trap restore EXIT

make test
make release-artifacts VERSION="$VERSION"
make verify VERSION="$VERSION"

git add "${bumped[@]}"
git commit -m "chore(release): v$VERSION"
committed=1
git tag -a "v$VERSION" -m "$APP_NAME $VERSION"

echo ""
echo "Committed the release bump and tagged v$VERSION. Push it with:"
echo "  git push $REMOTE $branch"
echo "  git push $REMOTE v$VERSION"
