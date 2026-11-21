#!/usr/bin/env bash
# Stop badminton training (torchrun launcher + all train.py workers). Usage: bash stop_train.sh
PAT="scripts/rsl_rl/train.py"
pids=$(pgrep -f "$PAT")
[ -z "$pids" ] && { echo "No training processes found."; exit 0; }
ps -o pid,cmd -p $(echo $pids | tr ' ' ',') | cut -c1-150
pkill -TERM -f "$PAT"
for i in $(seq 15); do pgrep -f "$PAT" >/dev/null || break; sleep 1; done
if pgrep -f "$PAT" >/dev/null; then echo "Still alive after 15s, sending SIGKILL"; pkill -KILL -f "$PAT"; sleep 2; fi
pgrep -f "$PAT" >/dev/null && echo "WARNING: some processes remain" || echo "All training processes stopped."
nvidia-smi --query-gpu=index,memory.used --format=csv,noheader
