#!/usr/bin/env bash
# Tells whether a run of the ci is good, by the jobs that decide: the build of each platform and the tests. The machines
# that compile a share do not count, and GitHub fails the run when one of them was never found.
# usage: ci-passed.sh <run id>
set -euo pipefail

jobs="$(gh api --paginate "repos/$GITHUB_REPOSITORY/actions/runs/$1/jobs?per_page=100" \
    --jq '.jobs[] | select(.name | test("/ Compile |/ Plugins") | not) | "\(.conclusion)\t\(.name)"')"
passed=true
for name in "Linux / Build" "Windows / Build" "macOS / Build" "Linux / Tests 1" "Linux / Tests 2" "Linux / Tests 3"; do
    if ! grep -qxF "$(printf 'success\t%s' "$name")" <<< "$jobs"; then
        echo "Not a success: $name" >&2
        passed=false
    fi
done
echo "$passed"
