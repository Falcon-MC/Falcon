#!/usr/bin/env bash
# Starts the server in a folder and stops it as soon as its log holds every line given, 120 seconds at most.
# usage: load-plugin.sh <folder> <server> <line>...
set -euo pipefail

folder="$1"
server="$(realpath "$2")"
shift 2
cd "$folder"

found() {
    grep -qsF -- "$1" console.log server.log
}

"$server" --no-wizard < /dev/null > console.log 2>&1 &
pid=$!

for _ in $(seq 240); do
    missing=0
    for line in "$@"; do
        found "$line" || missing=1
    done
    if [ "$missing" = 0 ] || ! kill -0 "$pid" 2> /dev/null; then
        break
    fi
    sleep 0.5
done

kill -TERM "$pid" 2> /dev/null || true
for _ in $(seq 60); do
    kill -0 "$pid" 2> /dev/null || break
    sleep 0.5
done
if kill -KILL "$pid" 2> /dev/null; then
    echo "::warning::The server did not stop within 30 seconds"
fi
wait "$pid" 2> /dev/null || true

cat console.log
for line in "$@"; do
    found "$line" || { echo "::error::Not in the log: $line"; exit 1; }
done
