#!/usr/bin/env bash
set -Eeuo pipefail

python -m data.help__init_db

/usr/local/bin/logwatch-checker &
checker_pid=$!
uvicorn controller.server:app --host 0.0.0.0 --port 9000 &
server_pid=$!

shutdown() {
    trap - EXIT INT TERM
    kill "$server_pid" "$checker_pid" 2>/dev/null || true
    wait "$server_pid" 2>/dev/null || true
    wait "$checker_pid" 2>/dev/null || true
}

trap shutdown EXIT
trap 'exit 143' TERM
trap 'exit 130' INT

set +e
wait -n "$checker_pid" "$server_pid"
status=$?
set -e
exit "$status"