#!/usr/bin/env bash
# Keeps only the newest cache of a name on this branch, and none of the other branches: 10 GB is all the repository has,
# and past it GitHub throws away caches that are still in use.
# usage: prune-caches.sh <key prefix>
set -euo pipefail

prefix="$1"
gh cache list -R "$GITHUB_REPOSITORY" --key "$prefix" --sort created_at --order desc --limit 100 \
    --json id,key,ref --jq '.[] | [.id, .ref, .key] | @tsv' |
    awk -F '\t' -v ref="$GITHUB_REF" '$2 == ref && !kept { kept = 1; next } { print $1 "\t" $3 " (" $2 ")" }' |
    while IFS=$'\t' read -r id name; do
        echo "Deleting $name"
        gh cache delete "$id" -R "$GITHUB_REPOSITORY" || true
    done
