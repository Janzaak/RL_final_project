#!/usr/bin/env bash
# Monitor training. Read-only: never touches training processes.
#
#   bash monitor.sh                 # progress bars + remaining time (add --all to include finished runs)
#   bash monitor.sh watch [sec]     # refresh every [10] s, Ctrl+C to quit
#   bash monitor.sh tb [port]       # start TensorBoard in the background [6006]
#   bash monitor.sh tb-stop         # stop the TensorBoard started by this script
set -euo pipefail
cd "$(dirname "$0")"
PY=/lizekai/xinze/envs/rl_train/bin/python
LOGDIR=$PWD/logs/rsl_rl/badmintonlab_game
PIDFILE=/tmp/badminton_tensorboard.pid     # "<pid> <port>"
TBLOG=/tmp/badminton_tensorboard.log
SSH_HOST=${SSH_HOST:-rsi}

tb_alive() {  # true if the recorded pid is still our TensorBoard (guards against pid reuse)
    [[ -f $PIDFILE ]] || return 1
    read -r TB_PID TB_PORT < "$PIDFILE"
    tr '\0' ' ' < "/proc/$TB_PID/cmdline" 2>/dev/null | grep -qF -- "--logdir $LOGDIR"
}

tb_hint() {
    echo "在自己电脑上运行（保持窗口不关）:  ssh -N -L $1:localhost:$1 $SSH_HOST"
    echo "然后用浏览器打开:                  http://localhost:$1"
}

tb_up() { curl -s --noproxy '*' -o /dev/null --max-time 3 "http://localhost:$1/"; }

case ${1:-status} in
    status) "$PY" progress.py "${@:2}";;
    --all)  "$PY" progress.py --all;;
    watch)
        while true; do
            out=$(FORCE_COLOR=1 "$PY" progress.py) || true
            clear; echo "$out"; sleep "${2:-10}"
        done;;
    tb)
        port=${2:-6006}
        if tb_alive; then
            echo "TensorBoard 已在运行 (pid $TB_PID, 端口 $TB_PORT)"; tb_hint "$TB_PORT"; exit 0
        fi
        if (exec 3<>"/dev/tcp/127.0.0.1/$port") 2>/dev/null; then
            echo "端口 $port 已被占用，换一个:  bash monitor.sh tb $((port + 1))" >&2; exit 1
        fi
        # CUDA hidden: TensorBoard must not take GPU memory from training.
        CUDA_VISIBLE_DEVICES= setsid nohup "$PY" -m tensorboard.main --logdir "$LOGDIR" --port "$port" \
            --reload_interval 30 > "$TBLOG" 2>&1 < /dev/null &
        pid=$!
        echo "$pid $port" > "$PIDFILE"
        echo "正在启动 TensorBoard ..."
        for _ in $(seq 60); do
            if tb_up "$port"; then echo "TensorBoard 已启动 (pid $pid)"; tb_hint "$port"; exit 0; fi
            kill -0 "$pid" 2>/dev/null || break
            sleep 1
        done
        echo "启动失败或超时，日志 $TBLOG:" >&2; tail -15 "$TBLOG" >&2; exit 1;;
    tb-stop)
        if tb_alive; then kill "$TB_PID"; echo "已停止 TensorBoard (pid $TB_PID)"; else echo "TensorBoard 没有在运行"; fi
        rm -f "$PIDFILE";;
    *) sed -n 2,7p "$0";;
esac
