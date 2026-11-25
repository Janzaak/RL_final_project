#!/usr/bin/env bash
# Launch reward variants of the badminton task in parallel, one variant per GPU.
#
#   bash train_variants.sh list                          # show variants
#   bash train_variants.sh all "0 1 2 5 6 7 8"           # launch every variant, one per listed GPU (in order)
#   bash train_variants.sh <variant> <gpu> [extra args]  # launch one variant
#   bash train_variants.sh stop <variant|all>            # stop one / all variants
#   bash train_variants.sh status                        # latest iteration + key metrics of each variant
#
# Env options: NUM_ENVS [2048] courts per GPU, ITERS_SCRATCH [6000], ITERS_RESUME [3000],
#              RESUME_CKPT [model_14999.pt of run 2026-11-21_08-57-36]
#
# All variants use the evaluation-aligned physics (1 ms x 20) and rules (serve <= 1.15 m, double hit),
# plus the fall termination. Defaults (from dual_agent_env_cfg.py): fall cost -15, upright +1/s,
# fall = root < 0.45 m or tilt > 60 deg. Hydra overrides must be floats ("-30.0", not "-30").
set -euo pipefail
cd "$(dirname "$0")"
TRAIN_DIR=$(pwd)
PY=/lizekai/xinze/envs/rl_train/bin/python
NUM_ENVS=${NUM_ENVS:-2048}
ITERS_SCRATCH=${ITERS_SCRATCH:-6000}
ITERS_RESUME=${ITERS_RESUME:-3000}
RESUME_CKPT=${RESUME_CKPT:-$TRAIN_DIR/logs/rsl_rl/badmintonlab_game/2026-11-21_08-57-36/model_14999.pt}
# rcv* variants continue from a policy that already stands and serves (v_resume) to learn receiving.
RCV_CKPT=${RCV_CKPT:-$TRAIN_DIR/logs/rsl_rl/badmintonlab_game/2026-11-25_08-23-15_v_resume/model_16000.pt}
ITERS_RCV=${ITERS_RCV:-5000}
LIBGLU_DIR=/lizekai/xinze/envs/extra_lib  # for machines without libGLU.so.1
LOG_DIR=$TRAIN_DIR/logs_variants
mkdir -p "$LOG_DIR"

VARIANTS=(base resume fall30 up3 up0 strict resume_fall30
          rcv rcv_ent rcv_soft rcv_soft_ent rcv_fall10 rcv_slow rcv_scratch)

fall_w() { echo "env.rewards.fallen.weight=$1 env.player_1_rewards.fallen.weight=$1"; }
up_w()   { echo "env.rewards.upright.weight=$1 env.player_1_rewards.upright.weight=$1"; }
fall_def() {  # $1 = min root height (m), $2 = max tilt (deg): applied to termination + both players' terms
    local o="" t
    for t in env.rewards.fallen env.rewards.upright env.player_1_rewards.fallen env.player_1_rewards.upright \
             env.terminations.robot_fallen; do
        o+=" $t.params.minimum_height=$1 $t.params.max_tilt_deg=$2"
    done
    echo "$o"
}

both() { echo "env.rewards.$1 env.player_1_rewards.$1"; }  # $1 = <term>.<field>=<value>
# Stronger, longer-range pull of the racket towards the incoming shuttle (default -0.25, sigma 0.45 m).
rcv_w()  { echo "$(both interval_approach.weight=-4.0) $(both interval_approach.params.distance_sigma=1.0)"; }
soft_w() { echo "$(both rally_result.weight=3.0)"; }  # weaker incentive to ace the serve (default 10)
ENT="agent.algorithm.entropy_coef=0.005"              # more exploration (default 0.001)

describe() {
    case $1 in
        base)          echo "from scratch | fall -15, upright +1, fall = <0.45 m / >60 deg (defaults)";;
        resume)        echo "resume 14999 | defaults";;
        fall30)        echo "from scratch | fall -30";;
        up3)           echo "from scratch | upright +3";;
        up0)           echo "from scratch | upright 0 (termination + fall cost only)";;
        strict)        echo "from scratch | stricter fall: <0.55 m / >45 deg (keeps a more upright ready stance)";;
        resume_fall30) echo "resume 14999 | fall -30";;
        rcv)           echo "resume v_resume | approach -4 / sigma 1.0";;
        rcv_ent)       echo "rcv + entropy 0.005";;
        rcv_soft)      echo "rcv + rally result 3";;
        rcv_soft_ent)  echo "rcv + rally result 3 + entropy 0.005";;
        rcv_fall10)    echo "rcv + rally result 3 + entropy 0.005 + fall -10";;
        rcv_slow)      echo "rcv + rally result 3 + entropy 0.005 + target shot speed 6 m/s";;
        rcv_scratch)   echo "from scratch | same rewards as rcv_soft_ent";;
        *) return 1;;
    esac
}

variant_args() {  # prints: <mode> <hydra overrides...>
    case $1 in
        base)          echo "scratch";;
        resume)        echo "resume";;
        fall30)        echo "scratch $(fall_w -30.0)";;
        up3)           echo "scratch $(up_w 3.0)";;
        up0)           echo "scratch $(up_w 0.0)";;
        strict)        echo "scratch $(fall_def 0.55 45.0)";;
        resume_fall30) echo "resume $(fall_w -30.0)";;
        rcv)           echo "rcv $(rcv_w)";;
        rcv_ent)       echo "rcv $(rcv_w) $ENT";;
        rcv_soft)      echo "rcv $(rcv_w) $(soft_w)";;
        rcv_soft_ent)  echo "rcv $(rcv_w) $(soft_w) $ENT";;
        rcv_fall10)    echo "rcv $(rcv_w) $(soft_w) $ENT $(fall_w -10.0)";;
        rcv_slow)      echo "rcv $(rcv_w) $(soft_w) $ENT $(both outgoing_quality.params.target_speed=6.0)";;
        rcv_scratch)   echo "scratch $(rcv_w) $(soft_w) $ENT";;
        *) echo "Unknown variant: $1 (see: bash $0 list)" >&2; return 1;;
    esac
}

launch() {  # $1 variant, $2 gpu, rest: extra args
    local v=$1 gpu=$2; shift 2
    local spec mode overrides iters resume_args=()
    spec=$(variant_args "$v")
    mode=${spec%% *}
    overrides=${spec#"$mode"}
    if [[ $mode == resume ]]; then
        [[ -f $RESUME_CKPT ]] || { echo "Missing RESUME_CKPT: $RESUME_CKPT" >&2; return 1; }
        iters=$ITERS_RESUME; resume_args=(--resume --checkpoint "$RESUME_CKPT")
    elif [[ $mode == rcv ]]; then
        [[ -f $RCV_CKPT ]] || { echo "Missing RCV_CKPT: $RCV_CKPT" >&2; return 1; }
        iters=$ITERS_RCV; resume_args=(--resume --checkpoint "$RCV_CKPT")
    else
        iters=$ITERS_SCRATCH
    fi
    if pgrep -f -- "--run_name v_${v}( |$)" >/dev/null; then
        echo "Variant $v is already running; stop it first (bash $0 stop $v)" >&2; return 1
    fi
    if ! ldconfig -p | grep 'libGLU\.so\.1' >/dev/null; then
        export LD_LIBRARY_PATH=$LIBGLU_DIR${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
    fi
    # shellcheck disable=SC2086
    OMNI_KIT_ACCEPT_EULA=YES CUDA_VISIBLE_DEVICES=$gpu setsid nohup "$PY" scripts/rsl_rl/train.py --headless \
        --num_envs "$NUM_ENVS" --max_iterations "$iters" --run_name "v_$v" "${resume_args[@]}" \
        $overrides "$@" > "$LOG_DIR/$v.log" 2>&1 < /dev/null &
    printf "Started %-14s on GPU %s (pid %s, %s iters): %s\n  log: %s\n" \
        "$v" "$gpu" "$!" "$iters" "$(describe "$v")" "$LOG_DIR/$v.log"
}

status() {
    printf "%-14s %-12s %-8s %-8s %-8s %-8s %-8s\n" variant iteration ep_len fallen serve srv_hi dbl_hit
    local v f
    for v in "${VARIANTS[@]}"; do
        f=$LOG_DIR/$v.log
        [[ -f $f ]] || continue
        awk -v v="$v" '
            /Learning iteration/ { match($0, /[0-9]+\/[0-9]+/); it = substr($0, RSTART, RLENGTH) }
            /Mean episode length/ { el = $NF }
            /Episode_Termination\/robot_fallen/ { fa = $NF }
            /Metrics\/Rally\/serve_rate/ { sr = $NF }
            /serve_height_fault_rate/ { sh = $NF }
            /double_hit_fault_rate/ { dh = $NF }
            /Traceback/ { err = 1 }
            END { printf "%-14s %-12s %-8s %-8s %-8s %-8s %-8s%s\n", v, it, el, fa, sr, sh, dh, (err ? "  <-- ERROR, see log" : "") }' "$f"
    done
    echo "fallen = share of episodes ended by a fall; serve = share where the server touched the shuttle."
}

case ${1:-} in
    list)
        for v in "${VARIANTS[@]}"; do printf "  %-14s %s\n" "$v" "$(describe "$v")"; done;;
    all)
        read -r -a GPUS <<< "${2:?usage: bash $0 all \"<gpu ids>\"}"
        (( ${#GPUS[@]} >= ${#VARIANTS[@]} )) || echo "Note: ${#GPUS[@]} GPUs for ${#VARIANTS[@]} variants; launching the first ${#GPUS[@]}."
        for i in "${!VARIANTS[@]}"; do
            (( i < ${#GPUS[@]} )) || break
            launch "${VARIANTS[$i]}" "${GPUS[$i]}"
        done;;
    stop)
        t=${2:?usage: bash $0 stop <variant|all>}
        pat=$([[ $t == all ]] && echo "--run_name v_" || echo "--run_name v_${t}( |$)")
        pkill -TERM -f -- "$pat" || true; sleep 10; pkill -KILL -f -- "$pat" || true
        echo "Stopped: $t";;
    status)
        status;;
    ""|-h|--help)
        sed -n 2,16p "$0";;
    *)
        launch "$1" "${2:?usage: bash $0 <variant> <gpu>}" "${@:3}";;
esac
