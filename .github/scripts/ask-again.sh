#!/usr/bin/env bash
# Runs a job again when GitHub found no machine for it: cancelled after fifteen minutes, before anything of it ran.
# One that ran and failed is left alone.
# usage: ask-again.sh <run id>
set -euo pipefail

api="repos/$GITHUB_REPOSITORY"
IFS=$'\t' read -r workflow branch event <<< "$(gh api "$api/actions/runs/$1" \
    --jq '[.workflow_id, .head_branch, .event] | @tsv')"

# asked again, the run of an older push would take the place of a newer one that waits its turn
newest="$(gh api -X GET "$api/actions/workflows/$workflow/runs" -f branch="$branch" -f event="$event" -F per_page=1 \
    --jq '.workflow_runs[0].id')"
if [ "$newest" != "$1" ]; then
    echo "A newer run replaced this one"
    exit 0
fi

# a machine that compiles a share is only a head start: the build does without
cancelled="$(gh api --paginate "$api/actions/runs/$1/jobs?per_page=100" \
    --jq '.jobs[] | select(.conclusion == "cancelled" and (.name | test("/ Compile ") | not)) | .id')"
for job in $cancelled; do
    if gh api "$api/check-runs/$job/annotations" --jq '.[].message' | grep -qF "was not acquired by Runner"; then
        echo "No machine was found for job $job: asking again"
        [ -n "${DRY_RUN:-}" ] || gh api -X POST "$api/actions/jobs/$job/rerun"
        exit 0
    fi
done
echo "Every job that matters had a machine"
