# BadmintonLab-Game

Booster T1 羽毛球机器人共享策略自对弈训练，基于 Isaac Lab 和 RSL-RL PPO。

## 安装
环境要求：

**务必使用 Isaac Lab 2.3.2 和 Isaac Sim 5.1.0。**

- Python 3.11
- Isaac Lab 2.3.2
- Isaac Sim 5.1.0
- PyTorch 2.7

```bash
python -m pip install -e source/badmintonlab_game
```

## 训练

```bash
python scripts/rsl_rl/train.py --headless
```

默认任务为 `BadmintonLab-Game`。可以先用较少球场进行冒烟检查：

```bash
python scripts/rsl_rl/train.py --headless --num_envs 4 --max_iterations 2
```

## train.sh

  - --num_envs 是每张卡的球场数，8 卡一共 16384 个球场。每一轮收集的数据是单卡的 8 倍，所以我把轮数从单卡计划的 20000 降到了 6000 左右。看曲线还在涨就用 --resume 接着训。
  - 日志和 checkpoint 只由 0 号进程写，位置还是 logs/rsl_rl/badmintonlab_game/<时间戳>/，每 500 轮存一次。用 tensorboard --logdir logs/rsl_rl 查看曲线。
  - 从 checkpoint 接着训：在上面的命令后面加 --resume --load_run <run名> --checkpoint model_XXXX.pt。
  - 显存不够或速度太慢：先把 --num_envs 调到 1024。
  - 想快速确认 8 卡能跑通：可以先用 --num_envs 64 --max_iterations 20 试一次。
