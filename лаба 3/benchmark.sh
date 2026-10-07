#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
printf 'n,threads,time_seconds,speedup,efficiency\n'
for n in 128 256 512 768 1024 1536 2048; do
    baseline=''
    for threads in 1 2 4 8; do
        output=$(./gauss --generate "$n" --threads "$threads" --repeats 3)
        time=$(printf '%s\n' "$output" | sed -n 's/^time_seconds=\([0-9.]*\).*/\1/p')
        if [[ -z "$time" ]]; then
            printf 'Missing timing for n=%s threads=%s\n' "$n" "$threads" >&2
            exit 1
        fi
        if [[ "$threads" == 1 ]]; then baseline="$time"; fi
        awk -v n="$n" -v threads="$threads" -v time="$time" -v baseline="$baseline" \
            'BEGIN { printf "%d,%d,%.9f,%.3f,%.3f\n", n, threads, time, baseline/time, baseline/time/threads }'
    done
done
