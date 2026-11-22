#!/usr/bin/env bash
# Evaluate a training checkpoint against model_test.pt on BOTH sides (can run while training is going on).
#
# Usage:
#   bash eval_ckpt.sh                       # latest run, second-newest checkpoint (newest may be mid-write)
#   bash eval_ckpt.sh <run_dir>             # same, for a given run directory
#   bash eval_ckpt.sh <path/to/model_N.pt>  # a specific checkpoint
# Env options (defaults in brackets):
#   GPU [1]        card to evaluate on; avoid the training card and 3/4 (used by others)
#   NUM_ENVS [20]  courts played in parallel
#   RALLIES [10]   rallies per court, per side  -> 2*NUM_ENVS*RALLIES rallies in total
#   SIDES ["0 1"]  which side(s) our model plays: 0 = player_0, 1 = player_1
#   VIDEO [1]      1 = also render a 20 s MP4 per side, 0 = skip
#   OPPONENT [model_test.pt]
set -euo pipefail

TEST_DIR=$(cd "$(dirname "$0")" && pwd)
TRAIN_DIR=$(cd "$TEST_DIR/../train" && pwd)
TRAIN_PY=/lizekai/xinze/envs/rl_train/bin/python
TEST_PY=/lizekai/xinze/envs/rl_test/bin/python
GPU=${GPU:-1}; NUM_ENVS=${NUM_ENVS:-20}; RALLIES=${RALLIES:-10}; VIDEO=${VIDEO:-1}; SIDES=${SIDES:-"0 1"}
OPPONENT=$(realpath "${OPPONENT:-$TEST_DIR/model_test.pt}")
export OMNI_KIT_ACCEPT_EULA=YES CUDA_VISIBLE_DEVICES=$GPU

# ---- 1. pick checkpoint ----
ARG=${1:-}
if [[ -f "$ARG" ]]; then
    CKPT=$(realpath "$ARG")
else
    RUN=${ARG:-$TRAIN_DIR/logs/rsl_rl/badmintonlab_game/$(ls -t "$TRAIN_DIR/logs/rsl_rl/badmintonlab_game" | head -1)}
    mapfile -t CKPTS < <(ls "$RUN"/model_*.pt 2>/dev/null | sort -t_ -k2 -n)
    (( ${#CKPTS[@]} >= 2 )) || { echo "Need >=2 checkpoints in $RUN (found ${#CKPTS[@]})"; exit 1; }
    CKPT=$(realpath "${CKPTS[-2]}")
fi
RUN_NAME=$(basename "$(dirname "$CKPT")")
ITER=$(basename "$CKPT" .pt | sed 's/model_//')
OUT=$TEST_DIR/outputs/eval/${RUN_NAME}_it${ITER}
mkdir -p "$OUT"
echo "[1/3] Checkpoint: $CKPT  ->  $OUT"

# ---- 2. export TorchScript ----
POLICY=$OUT/policy.pt
"$TRAIN_PY" "$TRAIN_DIR/scripts/rsl_rl/export_jit.py" "$CKPT" -o "$POLICY"
cd "$TEST_DIR"

# ---- submission bundle: player_cfg.py + policy.pt in one folder ----
PLAYER_CFG_SRC=$TEST_DIR/source/badmintonlab_game/badmintonlab_game/tasks/manager_based/badmintonlab_game/player0_cfg.py
SUBMIT=$OUT/submission
mkdir -p "$SUBMIT"
cp "$PLAYER_CFG_SRC" "$SUBMIT/player_cfg.py"
cp "$POLICY" "$SUBMIT/policy.pt"
echo "      Submission files saved to: $SUBMIT/  (player_cfg.py, policy.pt)"

# Print "player_0_total player_1_total courts" from a play.log.
# [RESULT] may be printed twice per court, so keep each court's last line.
score_log() {
    grep -aE '\[(RESULT|SCORE)\] Court [0-9]+: ' "$1" | awk '
        { match($0, /Court [0-9]+/); c = substr($0, RSTART + 6, RLENGTH - 6)
          if (match($0, /\([0-9]+:[0-9]+\)/)) { split(substr($0, RSTART + 1, RLENGTH - 2), v, ":") }
          else if (match($0, /player_0 [0-9]+ : [0-9]+/)) { split(substr($0, RSTART + 9, RLENGTH - 9), v, " : ") }
          a[c] = v[1]; b[c] = v[2] }
        END { for (c in a) { x += a[c]; y += b[c] }; print x + 0, y + 0, length(a) }'
}

# ---- 3. matches vs opponent, our model on each side ----
TOTAL_OURS=0; TOTAL_OPP=0
: > "$OUT/summary.txt"
for SIDE in $SIDES; do
    if [[ "$SIDE" == "0" ]]; then P0=$POLICY; P1=$OPPONENT; else P0=$OPPONENT; P1=$POLICY; fi
    LOG=$OUT/play_side${SIDE}.log
    echo "[2/3] Side $SIDE (ours = player_$SIDE): $NUM_ENVS courts x $RALLIES rallies on GPU $GPU vs $(basename "$OPPONENT") ..."
    "$TEST_PY" scripts/rsl_rl/play.py --headless \
        --player0_checkpoint "$P0" --player1_checkpoint "$P1" \
        --num_envs "$NUM_ENVS" --num_rallies "$RALLIES" > "$LOG" 2>&1 \
        || { echo "play.py failed, see $LOG"; tail -20 "$LOG"; exit 1; }
    read -r S0 S1 COURTS < <(score_log "$LOG")
    if [[ "$SIDE" == "0" ]]; then OURS=$S0; OPP=$S1; else OURS=$S1; OPP=$S0; fi
    TOTAL_OURS=$((TOTAL_OURS + OURS)); TOTAL_OPP=$((TOTAL_OPP + OPP))
    awk -v s="$SIDE" -v o="$OURS" -v p="$OPP" -v c="$COURTS" 'BEGIN { n = o + p
        printf "      Side %s: ours %d : %d opponent  (%d rallies over %d courts, win rate %.1f%%)\n", s, o, p, n, c, n ? 100 * o / n : 0 }' \
        | tee -a "$OUT/summary.txt"
done
awk -v o="$TOTAL_OURS" -v p="$TOTAL_OPP" 'BEGIN { n = o + p
    printf "      Total : ours %d : %d opponent  (%d rallies, win rate %.1f%%)\n", o, p, n, n ? 100 * o / n : 0 }' \
    | tee -a "$OUT/summary.txt"

# ---- 4. videos ----
if [[ "$VIDEO" == "1" ]]; then
    for SIDE in $SIDES; do
        if [[ "$SIDE" == "0" ]]; then P0=$POLICY; P1=$OPPONENT; else P0=$OPPONENT; P1=$POLICY; fi
        echo "[3/3] Rendering video, side $SIDE ..."
        RAW=$OUT/match_side${SIDE}_raw.mp4
        if "$TEST_PY" scripts/rsl_rl/render.py \
            --player0_checkpoint "$P0" --player1_checkpoint "$P1" \
            --video_length 1000 --output "$RAW" > "$OUT/render_side${SIDE}.log" 2>&1; then
            # Label which robot is ours (falls back to the raw video if annotation fails).
            if "$TEST_PY" scripts/rsl_rl/annotate_video.py "$RAW" "$OUT/match_side${SIDE}.mp4" \
                --ours "$SIDE" --opponent_name "$(basename "$OPPONENT" .pt)" --title "${RUN_NAME} it${ITER}" \
                >> "$OUT/render_side${SIDE}.log" 2>&1; then
                rm -f "$RAW"; echo "      Video: $OUT/match_side${SIDE}.mp4"
            else
                echo "      Annotation failed (see $OUT/render_side${SIDE}.log); unlabelled video: $RAW"
            fi
        else
            echo "render.py failed, see $OUT/render_side${SIDE}.log"; tail -20 "$OUT/render_side${SIDE}.log"
        fi
    done
fi
echo "Done. Outputs in $OUT"
echo "Submission files: $SUBMIT/player_cfg.py"
echo "                  $SUBMIT/policy.pt"
