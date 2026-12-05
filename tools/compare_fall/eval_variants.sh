#!/usr/bin/env bash
# Compare training variants in the EVALUATION env (test/, 1 ms physics, official rules), self-play.
#
#   bash eval_variants.sh "1 2"                 # all variants, newest-but-one checkpoint, on GPUs 1 and 2
#   ITER=3000 bash eval_variants.sh "1 2"       # a specific iteration (model_<ITER>.pt) for every variant
#   VARIANTS="base strict" bash eval_variants.sh "1"
#   VARIANTS=ret ITER=5500 bash eval_variants.sh "0 1 2 3 4 5 6 7"   # only the 16 return-reward runs
#
# Each variant's policy plays both sides; prints serve / fall / return statistics (see compare_fall.py).
# Pick models by retNet% (real return over the net) and rcvWon%, not touch% (racket contact only).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
RL=$(cd "$HERE/../.." && pwd)
RUNS=$RL/train/logs/rsl_rl/badmintonlab_game
TRAIN_PY=/lizekai/xinze/envs/rl_train/bin/python
TEST_PY=/lizekai/xinze/envs/rl_test/bin/python
# Machines without libGLU.so.1 (e.g. rsi5): Isaac Sim hangs at start-up unless it can find one.
if ! ldconfig -p | grep -q 'libGLU\.so\.1'; then
    export LD_LIBRARY_PATH=/lizekai/xinze/envs/extra_lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
fi
read -r -a GPUS <<< "${1:?usage: bash $0 \"<gpu ids>\"}"
RET_SWEEP="ret3 ret5 ret10 ret20 ret5_oq ret10_oq ret5_fall10 ret5_ent1 ret5_win10 ret5_appr8 ret5_s2 ret5_s3 ret10_s2 ret5_oq_s2 ret10_oq_s2 ret5_fall10_s2"
VARIANTS=${VARIANTS:-"base resume fall30 up3 up0 strict resume_fall30 rcv rcv_ent rcv_soft rcv_soft_ent rcv_fall10 rcv_slow rcv_scratch $RET_SWEEP"}
[[ $VARIANTS == ret ]] && VARIANTS=$RET_SWEEP
NUM_ENVS=${NUM_ENVS:-64}
MAX_STEPS=${MAX_STEPS:-2000}
OUT_ROOT=$HERE/results/$(date +%m%d_%H%M)
mkdir -p "$OUT_ROOT"

jobs_list=()
for v in $VARIANTS; do
    run=$(ls -td "$RUNS"/*_v_"$v" 2>/dev/null | head -1 || true)
    [[ -n $run ]] || { echo "skip $v: no run directory"; continue; }
    if [[ -n ${ITER:-} ]]; then
        ckpt=$run/model_${ITER}.pt
    else
        mapfile -t c < <(ls "$run"/model_*.pt 2>/dev/null | sort -V)
        (( ${#c[@]} >= 2 )) || { echo "skip $v: fewer than 2 checkpoints"; continue; }
        ckpt=${c[-2]}
    fi
    [[ -f $ckpt ]] || { echo "skip $v: $ckpt not found"; continue; }
    it=$(basename "$ckpt" .pt); it=${it#model_}
    d=$OUT_ROOT/${v}_it${it}; mkdir -p "$d"
    "$TRAIN_PY" "$RL/train/scripts/rsl_rl/export_jit.py" "$ckpt" -o "$d/policy.pt" > "$d/export.log" 2>&1 \
        || { echo "skip $v: export failed ($d/export.log)"; continue; }
    jobs_list+=("$v|$it|$d")
done
(( ${#jobs_list[@]} )) || { echo "Nothing to evaluate."; exit 1; }

echo "Evaluating ${#jobs_list[@]} variants on GPUs: ${GPUS[*]}  ->  $OUT_ROOT"
i=0
for j in "${jobs_list[@]}"; do
    IFS='|' read -r v it d <<< "$j"
    gpu=${GPUS[$((i % ${#GPUS[@]}))]}
    ( cd "$d" && OMNI_KIT_ACCEPT_EULA=YES CUDA_VISIBLE_DEVICES=$gpu "$TEST_PY" "$HERE/compare_fall.py" \
        --task BadmintonLab-Game-Play --policy "$d/policy.pt" --num_envs "$NUM_ENVS" --max_steps "$MAX_STEPS" \
        --out "$d/result.json" > "$d/compare.log" 2>&1 || echo "  $v failed, see $d/compare.log" ) &
    i=$((i + 1))
    (( i % ${#GPUS[@]} == 0 )) && wait   # one job per GPU at a time
done
wait

printf "\n%-14s %-6s %-8s %-8s %-10s %-10s %-8s %-9s %-7s %-8s %-8s %-8s %-8s %-6s\n" variant iter rallies serve% srvFall% recvFall% touch% "srv>1.15%" srv_h srvNet% retNet% rcvWon% 3hits% hits
for j in "${jobs_list[@]}"; do
    IFS='|' read -r v it d <<< "$j"
    [[ -f $d/result.json ]] || { printf "%-14s %-6s (no result)\n" "$v" "$it"; continue; }
    "$TEST_PY" - "$d/result.json" "$v" "$it" <<'PY'
import json, sys
r = json.load(open(sys.argv[1]))
f = lambda k: "-" if r.get(k) is None else str(r[k])
print(f"{sys.argv[2]:<14} {sys.argv[3]:<6} {f('rallies'):<8} {f('serve_rate_%'):<8} {f('server_fell_after_serve_%'):<10} "
      f"{f('receiver_fell_%'):<10} {f('receive_rate_given_serve_%'):<8} {f('serve_over_1.15m_%'):<9} {f('serve_height_median_m'):<7} "
      f"{f('serve_over_net_%'):<8} {f('return_over_net_%'):<8} {f('receiver_won_%'):<8} {f('rally_3plus_hits_%'):<8} {f('mean_hits_per_rally'):<6}")
PY
done
echo
echo "serve% = server touched the shuttle; srvFall% = server fell after serving; recvFall% = receiver fell;"
echo "touch% = receiver's racket touched the serve (NOT a real return); srvNet% = serve reached the receiver's half;"
echo "retNet% = after the receiver's touch the shuttle reached the server's half (real return); rcvWon% = receiver won the rally;"
echo "3hits% = rallies with >= 3 valid hits; hits = mean valid hits per rally. All % are of served rallies. Policies + JSON in: $OUT_ROOT"
echo "Pick the best, then: bash $RL/test/eval_ckpt.sh <run_dir>/model_<iter>.pt  (video + submission folder)"
