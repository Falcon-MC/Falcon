#!/usr/bin/env bash
# Prints the first compile errors of a build log as annotations, which GitHub shows on the commit.
# usage: show-errors.sh <log>
set -euo pipefail

grep -aE '^([A-Za-z]:)?[^ :]+:[0-9]+:[0-9]+: (fatal )?error: ' "$1" |
    sed -E 's#^[^ ]*/(Falcon\.(Server|Shared|Protocol|Network)/)#\1#' | awk '!seen[$0]++' | head -n 9 |
    sed -E 's/^([^ ]+):([0-9]+):([0-9]+): (fatal )?error: (.*)$/::error file=\1,line=\2,col=\3::\5/' || true
