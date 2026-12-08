#!/usr/bin/env bash
# Launch reward variants of the badminton task in parallel, one variant per GPU.
#
#   bash train_variants.sh list                          # show variants
#   bash train_variants.sh all "0 1 2 5 6 7 8"           # launch every variant, one per listed GPU (in order)
#   bash train_variants.sh <variant> <gpu> [extra args]  # launch one variant
#   bash train_variants.sh stop <variant|all>            # stop one / all variants
#   bash train_variants.sh status                        # latest iteration + key metrics of each variant
#   bash train_variants.sh many "<variants>" "<gpus>"    # launch a list of variants, one per GPU (in order)
#   bash train_variants.sh group rsi                     # launch the 8 return-reward runs planned for rsi (GPUs 0-7)
#   bash train_variants.sh group rsi5                    # ... and the other 8 for rsi5 (GPUs 0-7)
#
# A "_s<N>" suffix runs any variant with random seed N, e.g. ret5_s2 (the run is named v_ret5_s2).
# Before launching, a GPU that already uses > BUSY_MIB of memory is skipped (FORCE=1 to launch anyway).
# DRY_RUN=1 only prints what would be launched.
#
# Env options: NUM_ENVS [2048] courts per GPU, ITERS_SCRATCH [6000], ITERS_RESUME [3000],
#              RESUME_CKPT [model_14999.pt of run 2026-11-21_08-57-36], BUSY_MIB [2000], FORCE [0]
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
RET5_ENT1_CKPT=${RET5_ENT1_CKPT:-$TRAIN_DIR/logs/rsl_rl/badmintonlab_game/2026-11-29_15-52-22_v_ret5_ent1/model_5999.pt}
ITERS_OPPDR=${ITERS_OPPDR:-4000}
NOOPP_CKPT=${NOOPP_CKPT:-$TRAIN_DIR/logs/rsl_rl/badmintonlab_game/2026-12-06_00-33-29_v_ret5_ent1_noopp/model_5999.pt}
ITERS_NOOPP_CONT=${ITERS_NOOPP_CONT:-6000}
COMP_CKPT=${COMP_CKPT:-$TRAIN_DIR/logs/rsl_rl/badmintonlab_game/2026-12-07_00-59-05_v_ret5_ent1_noopp_cont/model_11998.pt}
ITERS_COMP=${ITERS_COMP:-3000}
LIBGLU_DIR=/lizekai/xinze/envs/extra_lib  # for machines without libGLU.so.1
LOG_DIR=$TRAIN_DIR/logs_variants
BUSY_MIB=${BUSY_MIB:-2000}
FORCE=${FORCE:-0}
mkdir -p "$LOG_DIR"

VARIANTS=(base resume fall30 up3 up0 strict resume_fall30
          rcv rcv_ent rcv_soft rcv_soft_ent rcv_fall10 rcv_slow rcv_scratch
          ret3 ret5 ret10 ret20 ret5_oq ret10_oq ret5_fall10 ret5_ent1 ret5_win10 ret5_appr8
          ret5_ent1_noopp ret5_ent1_oppdr ret5_ent1_noopp_cont ret10_ent1_noopp_cont ret5_ent2_noopp_cont
          comp_ret1_rally10 comp_ret2_rally15 comp_ret1_rally10_ent05)

# Return-reward sweep on all 16 GPUs (2026-11-29): 10 settings + a second / third seed of the main ones.
GROUP_rsi="ret3 ret5 ret10 ret20 ret5_oq ret10_oq ret5_fall10 ret5_ent1"
GROUP_rsi5="ret5_win10 ret5_appr8 ret5_s2 ret5_s3 ret10_s2 ret5_oq_s2 ret10_oq_s2 ret5_fall10_s2"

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
# Reward per real return: a non-serve hit after which the shuttle crosses the net (default 0 = off).
ret_w()  { echo "$(both return_success.weight=$1)"; }
RCV_SCRATCH="scratch $(rcv_w) $(soft_w) $ENT"         # rcv_scratch settings, the base of the ret* variants
noopp() {  # remove 31-dim opponent_* obs from both players (120 -> 89 dim)
    local p t o=""
    for p in player_0 player_1; do
        for t in opponent_heading_court opponent_pos_court opponent_projected_gravity opponent_joint_pos; do
            o+=" env.observations.$p.$t=null"
        done
    done
    echo "$o"
}
oppdr() {  # enable strong uniform noise on 31-dim opponent_* obs only (keeps 120-dim obs)
    local p o=""
    for p in player_0 player_1; do
        o+=" env.observations.$p.enable_corruption=True"
        o+=" env.observations.$p.opponent_heading_court.noise.n_min=-1.0 env.observations.$p.opponent_heading_court.noise.n_max=1.0"
        o+=" env.observations.$p.opponent_pos_court.noise.n_min=-1.5 env.observations.$p.opponent_pos_court.noise.n_max=1.5"
        o+=" env.observations.$p.opponent_projected_gravity.noise.n_min=-0.5 env.observations.$p.opponent_projected_gravity.noise.n_max=0.5"
        o+=" env.observations.$p.opponent_joint_pos.noise.n_min=-1.0 env.observations.$p.opponent_joint_pos.noise.n_max=1.0"
    done
    echo "$o"
}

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
        ret3)          echo "rcv_scratch + return reward 3";;
        ret5)          echo "rcv_scratch + return reward 5";;
        ret10)         echo "rcv_scratch + return reward 10";;
        ret20)         echo "rcv_scratch + return reward 20";;
        ret5_oq)       echo "rcv_scratch + return reward 5 + outgoing shot quality -2 (default -0.25)";;
        ret10_oq)      echo "rcv_scratch + return reward 10 + outgoing shot quality -2";;
        ret5_fall10)   echo "rcv_scratch + return reward 5 + fall -10";;
        ret5_ent1)     echo "rcv_scratch + return reward 5, entropy back to 0.001";;
        ret5_win10)    echo "rcv_scratch + return reward 5, rally result back to 10";;
        ret5_appr8)    echo "rcv_scratch + return reward 5 + approach -8 (instead of -4)";;
        ret5_ent1_noopp) echo "ret5_ent1 from scratch | 89-dim (no opponent obs)";;
        ret5_ent1_oppdr) echo "resume ret5_ent1 5999 | 120-dim + strong opponent obs uniform DR";;
        ret5_ent1_noopp_cont) echo "resume ret5_ent1_noopp 5999 | 89-dim (no opponent obs) +6000 iters";;
        ret10_ent1_noopp_cont) echo "resume ret5_ent1_noopp 5999 | 89-dim + return 10 +6000 iters";;
        ret5_ent2_noopp_cont) echo "resume ret5_ent1_noopp 5999 | 89-dim + entropy 0.002 +6000 iters";;
        comp_ret1_rally10) echo "resume s42_12k 11998 | 89-dim competitive FT: return 1.0 + rally 10.0 +3000 iters";;
        comp_ret2_rally15) echo "resume s42_12k 11998 | 89-dim competitive FT: return 2.0 + rally 15.0 +3000 iters";;
        comp_ret1_rally10_ent05) echo "resume s42_12k 11998 | 89-dim competitive FT: return 1.0 + rally 10.0 + ent 0.0005 +3000 iters";;
        *_s[0-9]*)     echo "$(describe "${1%_s*}") | seed ${1##*_s}";;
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
        rcv_scratch)   echo "$RCV_SCRATCH";;
        ret3)          echo "$RCV_SCRATCH $(ret_w 3.0)";;
        ret5)          echo "$RCV_SCRATCH $(ret_w 5.0)";;
        ret10)         echo "$RCV_SCRATCH $(ret_w 10.0)";;
        ret20)         echo "$RCV_SCRATCH $(ret_w 20.0)";;
        ret5_oq)       echo "$RCV_SCRATCH $(ret_w 5.0) $(both outgoing_quality.weight=-2.0)";;
        ret10_oq)      echo "$RCV_SCRATCH $(ret_w 10.0) $(both outgoing_quality.weight=-2.0)";;
        ret5_fall10)   echo "$RCV_SCRATCH $(ret_w 5.0) $(fall_w -10.0)";;
        # The next three spell the settings out: Hydra rejects the same key given twice.
        ret5_ent1)     echo "scratch $(rcv_w) $(soft_w) $(ret_w 5.0)";;
        ret5_win10)    echo "scratch $(rcv_w) $ENT $(ret_w 5.0)";;
        ret5_appr8)    echo "scratch $(both interval_approach.weight=-8.0) $(both interval_approach.params.distance_sigma=1.0) $(soft_w) $ENT $(ret_w 5.0)";;
        ret5_ent1_noopp) echo "scratch $(rcv_w) $(soft_w) $(ret_w 5.0) $(noopp)";;
        ret5_ent1_oppdr) echo "oppdr $(rcv_w) $(soft_w) $(ret_w 5.0) $(oppdr)";;
        ret5_ent1_noopp_cont) echo "noopp_cont $(rcv_w) $(soft_w) $(ret_w 5.0) $(noopp)";;
        ret10_ent1_noopp_cont) echo "noopp_cont $(rcv_w) $(soft_w) $(ret_w 10.0) $(noopp)";;
        ret5_ent2_noopp_cont) echo "noopp_cont $(rcv_w) $(soft_w) $(ret_w 5.0) agent.algorithm.entropy_coef=0.002 $(noopp)";;
        comp_ret1_rally10) echo "comp $(rcv_w) $(both rally_result.weight=10.0) $(ret_w 1.0) $(noopp)";;
        comp_ret2_rally15) echo "comp $(rcv_w) $(both rally_result.weight=15.0) $(ret_w 2.0) $(noopp)";;
        comp_ret1_rally10_ent05) echo "comp $(rcv_w) $(both rally_result.weight=10.0) $(ret_w 1.0) agent.algorithm.entropy_coef=0.0005 $(noopp)";;
        *_s[0-9]*)     variant_args "${1%_s*}";;  # same settings; the seed is added in launch()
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
    elif [[ $mode == oppdr ]]; then
        [[ -f $RET5_ENT1_CKPT ]] || { echo "Missing RET5_ENT1_CKPT: $RET5_ENT1_CKPT" >&2; return 1; }
        iters=$ITERS_OPPDR; resume_args=(--resume --checkpoint "$RET5_ENT1_CKPT")
    elif [[ $mode == noopp_cont ]]; then
        [[ -f $NOOPP_CKPT ]] || { echo "Missing NOOPP_CKPT: $NOOPP_CKPT" >&2; return 1; }
        iters=$ITERS_NOOPP_CONT; resume_args=(--resume --checkpoint "$NOOPP_CKPT")
    elif [[ $mode == comp ]]; then
        [[ -f $COMP_CKPT ]] || { echo "Missing COMP_CKPT: $COMP_CKPT" >&2; return 1; }
        iters=$ITERS_COMP; resume_args=(--resume --checkpoint "$COMP_CKPT")
    else
        iters=$ITERS_SCRATCH
    fi
    if [[ $v =~ _s([0-9]+)$ ]]; then
        set -- --seed "${BASH_REMATCH[1]}" "$@"
    fi
    if [[ ${DRY_RUN:-0} == 1 ]]; then
        # shellcheck disable=SC2086
        echo "[dry run] GPU $gpu: train.py --num_envs $NUM_ENVS --max_iterations $iters --run_name v_$v" \
             "${resume_args[*]} $overrides $*"
        return 0
    fi
    if pgrep -f -- "--run_name v_${v}( |$)" >/dev/null; then
        echo "Variant $v is already running; stop it first (bash $0 stop $v)" >&2; return 1
    fi
    local used
    used=$(nvidia-smi --query-gpu=memory.used --format=csv,noheader,nounits -i "$gpu" 2>/dev/null | tr -d ' ' || true)
    [[ -n $used ]] || { echo "Skip $v: GPU $gpu not found on $(hostname)" >&2; return 1; }
    if (( used > BUSY_MIB )) && [[ $FORCE != 1 ]]; then
        echo "Skip $v: GPU $gpu on $(hostname) already uses $used MiB (free it, or FORCE=1)" >&2; return 1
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
    printf "%-14s %-12s %-8s %-8s %-8s %-8s %-8s %-8s %-8s\n" variant iteration ep_len fallen serve srv_hi dbl_hit touch return
    local v f
    for f in "$LOG_DIR"/*.log; do  # every launched variant, including _s<N> seeds
        [[ -f $f ]] || continue
        v=$(basename "$f" .log)
        awk -v v="$v" '
            /Learning iteration/ { match($0, /[0-9]+\/[0-9]+/); it = substr($0, RSTART, RLENGTH) }
            /Mean episode length/ { el = $NF }
            /Episode_Termination\/robot_fallen/ { fa = $NF }
            /Metrics\/Rally\/serve_rate/ { sr = $NF }
            /serve_height_fault_rate/ { sh = $NF }
            /double_hit_fault_rate/ { dh = $NF }
            /receiver_touch_rate/ { tr = $NF }
            /real_return_rate/ { rr = $NF }
            /Traceback/ { err = 1 }
            END { printf "%-14s %-12s %-8s %-8s %-8s %-8s %-8s %-8s %-8s%s\n", v, it, el, fa, sr, sh, dh,
                         (tr == "" ? "-" : tr), (rr == "" ? "-" : rr), (err ? "  <-- ERROR, see log" : "") }' "$f"
    done
    echo "fallen = share of episodes ended by a fall; serve = share where the server touched the shuttle;"
    echo "touch = receiver touched the serve; return = receiver sent it back over the net (both per served episode)."
}

case ${1:-} in
    list)
        for v in "${VARIANTS[@]}"; do printf "  %-14s %s\n" "$v" "$(describe "$v")"; done;;
    all)
        read -r -a GPUS <<< "${2:?usage: bash $0 all \"<gpu ids>\"}"
        (( ${#GPUS[@]} >= ${#VARIANTS[@]} )) || echo "Note: ${#GPUS[@]} GPUs for ${#VARIANTS[@]} variants; launching the first ${#GPUS[@]}."
        for i in "${!VARIANTS[@]}"; do
            (( i < ${#GPUS[@]} )) || break
            launch "${VARIANTS[$i]}" "${GPUS[$i]}" || true
        done;;
    many|group)
        if [[ $1 == group ]]; then
            g=${2:?usage: bash $0 group <rsi|rsi5> [\"<gpu ids>\"]}
            var="GROUP_$g"
            [[ -n ${!var:-} ]] || { echo "Unknown group: $g (rsi or rsi5)" >&2; exit 1; }
            read -r -a VS <<< "${!var}"
            read -r -a GPUS <<< "${3:-0 1 2 3 4 5 6 7}"
        else
            read -r -a VS <<< "${2:?usage: bash $0 many \"<variants>\" \"<gpu ids>\"}"
            read -r -a GPUS <<< "${3:?usage: bash $0 many \"<variants>\" \"<gpu ids>\"}"
        fi
        (( ${#GPUS[@]} >= ${#VS[@]} )) || echo "Note: ${#GPUS[@]} GPUs for ${#VS[@]} variants; launching the first ${#GPUS[@]}."
        for i in "${!VS[@]}"; do
            (( i < ${#GPUS[@]} )) || break
            launch "${VS[$i]}" "${GPUS[$i]}" || true
            sleep 5  # stagger the Isaac Sim start-ups
        done;;
    stop)
        t=${2:?usage: bash $0 stop <variant|all>}
        pat=$([[ $t == all ]] && echo "--run_name v_" || echo "--run_name v_${t}( |$)")
        pkill -TERM -f -- "$pat" || true; sleep 10; pkill -KILL -f -- "$pat" || true
        echo "Stopped: $t";;
    status)
        status;;
    ""|-h|--help)
        sed -n 2,23p "$0";;
    *)
        launch "$1" "${2:?usage: bash $0 <variant> <gpu>}" "${@:3}";;
esac
