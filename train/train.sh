#!/usr/bin/env bash
# Single-GPU training. Usage: bash train.sh [extra args]   (stop with: bash stop_train.sh)
# Pick the card with GPU=<id>, e.g. GPU=5 bash train.sh  (default 0; avoid 3/4, used by others)
set -e
cd "$(dirname "$0")"
source /lizekai/xinze/envs/rl_train/bin/activate

export OMNI_KIT_ACCEPT_EULA=YES
export CUDA_VISIBLE_DEVICES=${GPU:-0}
LOG=train_gpu${CUDA_VISIBLE_DEVICES}.log

nohup python scripts/rsl_rl/train.py --headless \
    --num_envs 4096 --max_iterations 15000 \
    "$@" > "$LOG" 2>&1 &
echo "Started single-GPU training on GPU $CUDA_VISIBLE_DEVICES (pid $!). Log: $(pwd)/$LOG"
