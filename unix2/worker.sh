#!/bin/sh
set -eu

DATA_DIR="${DATA_DIR:-/data}"
LOCK_FILE="$DATA_DIR/.lock"
ID_FILE="/var/lib/concurrent-worker/id"

mkdir -p "$DATA_DIR" "$(dirname "$ID_FILE")"

if [ -s "$ID_FILE" ]; then
    CID="$(cat "$ID_FILE")"
else
    CID="$(cat /proc/sys/kernel/random/uuid)"
    printf '%s\n' "$CID" > "$ID_FILE"
fi

count=0
current_file=""

cleanup() {
    if [ -n "$current_file" ]; then
        rm -f -- "$current_file"
    fi
    exit 0
}
trap cleanup INT TERM HUP

exec 9>"$LOCK_FILE"

while :; do
    count=$((count + 1))

    flock 9
    n=1
    while [ -e "$DATA_DIR/$(printf '%03d' "$n")" ]; do
        n=$((n + 1))
    done
    current_file="$DATA_DIR/$(printf '%03d' "$n")"
    : > "$current_file"
    flock -u 9

    printf '%s %s\n' "$CID" "$count" > "$current_file"
    echo "[$CID] + ${current_file##*/} (#$count)"

    sleep 1

    rm -f -- "$current_file"
    echo "[$CID] - ${current_file##*/}"
    current_file=""

    sleep 1
done
