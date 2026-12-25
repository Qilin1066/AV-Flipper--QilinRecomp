#!/bin/sh
# The version of the downloads a workflow builds, on standard output: a release tag's own (v1.2.3 is 1.2.3), which
# must be the one CMakeLists.txt gives (check-tag.sh), or `git describe` for a build that no tag started.
#   tools/player-kit/version.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
case "${GITHUB_REF:-}" in
refs/tags/v*)
    version=${GITHUB_REF#refs/tags/v}
    sh "$here/check-tag.sh" "$version" >&2 ;;
*)
    version=$(git -C "$here" describe --tags --always --match 'v*')
    version=${version#v} ;;
esac
printf '%s\n' "$version"
