#!/bin/bash
# Background runner for Claude: waits for work/.run-request and runs
# build-and-probe.command with the variant written in it (window|thread).
# Only that one script can be started.  Close this window to stop.
cd "$(dirname "$0")"
echo "Nasluchiwacz build-and-probe: czekam na work/.run-request (zamknij okno, aby zatrzymac)"
while true; do
  if [ -f .run-request ]; then
    v=$(tr -cd 'a-z ' < .run-request | head -c 40)
    case "$v" in *full*) v=full ;; *thread*) v=thread ;; *both*) v="thread window" ;; *) v=window ;; esac
    rm -f .run-request .run-done
    echo "$(date '+%T') start: $v" | tee .run-running
    ./build-and-probe.command $v > /dev/null 2>&1
    rm -f .run-running
    date '+%F %T' > .run-done
    echo "$(date '+%T') koniec: $v"
  fi
  sleep 3
done
