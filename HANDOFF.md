# 交接文档：Booster T1 羽毛球大作业

更新时间：2026-11-29（北京时间）

- **目标**：B 级，即能稳定发球，并能完成一些简单的接发球。作业要求和评分见根目录的两个 PDF。
- **项目目录**：服务器 `rsi` 上的 `/lizekai/xinze/code/misc/rl/`（git 仓库）。`rsi`、`rsi1`～`rsi5` 共享 `/lizekai`，都可以用，每台 8 张 RTX 5090（`rsi4` 只有 4 张）。
- **详细实验参数**：`Report.md`。本文只写进度、用法和结论。

---

## 1. 当前进度

| 项目 | 状态 |
|---|---|
| 环境（uv） | 已装好：训练用 `/lizekai/xinze/envs/rl_train`，评测用 `/lizekai/xinze/envs/rl_test` |
| 稳定发球 | **已达到**：所有新实验自对弈发球率都约 100%，发球高度中位数 0.5～0.8 m（限高 1.15 m），基本不摔 |
| 接发球 | **未达到**：所有模型的回球过网率都是 **0%**（`Report.md` 6.7 节）。之前统计的“接发球 58.2% / 50.8%”只是接球方拍子碰到了球，球没有打回对面。目前约为 C 档 |
| 当前候选模型 | `train/logs/rsl_rl/badmintonlab_game/2026-11-25_11-41-44_v_rcv_fall10/model_20999.pt`<br>`train/logs/rsl_rl/badmintonlab_game/2026-11-25_11-42-05_v_rcv_scratch/model_5500.pt`<br>对 `model_test.pt` 的合计胜率分别为 89.4% 和 80.3%，视频和可提交文件在 `test/outputs/eval/<run>_it<iter>/`，见 `Report.md` 6.6 节 |
| 仍在训练 | 无，所有实验都已训练完成 |
| 课程报告 | 未写。`Report.md` 只是实验记录，不能直接提交 |

**接下来要做的**
1. 回球奖励实验（代码已改好，2026-11-29）：新增奖励项 `return_success`（非发球击球后球过网，一次性奖励，默认权重 0 即关闭），以及训练日志中的 `Metrics/Rally/receiver_touch_rate`、`Metrics/Rally/real_return_rate`。新变体都在 `rcv_scratch` 的基础上从零训练 6000 轮（约 17 小时），共 16 个 run 占满 rsi 和 rsi5 的 16 张卡：在 rsi 上 `bash train_variants.sh group rsi`，在 rsi5 上 `bash train_variants.sh group rsi5`（先停掉占卡程序；`DRY_RUN=1` 可先预览）。组合见 `bash train_variants.sh list`，`_s<N>` 后缀表示随机种子 N。看进度：`bash train_variants.sh status`（`return` 列为真实回球率）。评测：`VARIANTS=ret ITER=<轮数> bash eval_variants.sh "0 1 2 3 4 5 6 7"`。
2. 挑模型看 `eval_variants.sh` 的 `retNet%`（回球过网）和 `rcvWon%`（接球方赢），不要再看 `touch%`。相邻 checkpoint 波动大，要多测几个。
3. 现有模型（如 `rcv_scratch` model_5500）发球稳定、不摔，可作为 C 档的保底提交。
4. 准备提交文件（`player_cfg.py` 和 TorchScript 模型），写课程报告。

---

## 2. 目录结构

```
rl/
├── README.md            安装说明（uv）
├── Report.md            每组实验的设置和结果
├── train/               训练代码（Isaac Lab 任务 + RSL-RL PPO）
│   ├── train.sh             单卡训练
│   ├── train_variants.sh    批量启动 reward 变体实验
│   ├── stop_train.sh        停止本机所有训练
│   ├── monitor.sh           查看进度 / 启动 TensorBoard
│   ├── scripts/rsl_rl/export_jit.py   checkpoint → TorchScript
│   ├── logs/rsl_rl/badmintonlab_game/<run>/   checkpoint（每 500 轮）、params/*.yaml、TensorBoard 文件
│   └── logs_variants/<变体>.log               变体实验的终端日志
├── test/                评测代码（官方 play 分支）
│   ├── eval_ckpt.sh         与 model_test.pt 对打，两侧都测，可录视频
│   ├── model_test.pt        课程提供的对手模型
│   └── outputs/eval/<run>_it<iter>/   评测结果、视频和可提交的文件
└── tools/compare_fall/
    ├── eval_variants.sh     批量自对弈评测：发球率 / 触球率 / 回球过网率 / 摔倒率
    └── results/<日期_时间>/<变体>_it<iter>/result.json
```

代码修改：环境和 reward 在 `train/source/badmintonlab_game/badmintonlab_game/tasks/manager_based/badmintonlab_game/`，主要是 `dual_agent_env_cfg.py`（奖励权重、物理参数）、`dual_agent_env.py`（击球和回合判定）、`mdp/rewards.py`（奖励函数）。

---

## 3. 脚本用法

以下命令都在 `rsi`（或任一 `rsi*`）上执行。

### 3.1 训练

```bash
cd /lizekai/xinze/code/misc/rl/train

# 单次训练（默认 GPU 0，4096 个球场，15000 轮），日志在 train_gpu<id>.log
GPU=5 bash train.sh
GPU=5 bash train.sh env.rewards.fallen.weight=-30.0     # 后面可加 Hydra 覆盖参数

# 批量变体实验：每个变体一张卡，run 名为 v_<变体>
bash train_variants.sh list                      # 列出变体及其参数
bash train_variants.sh rcv_fall10 3              # 在 GPU 3 上启动一个变体
bash train_variants.sh all "0 1 2 3 4 5 6"       # 按顺序把每个变体放到列出的卡上
bash train_variants.sh status                    # 各变体最新轮数和关键指标
bash train_variants.sh stop rcv_fall10           # 停一个（stop all 停全部）

# 停掉本机所有 train.py（会停掉本机所有训练，包括别人的同名进程）
bash stop_train.sh
```

- 新增变体：在 `train_variants.sh` 的 `VARIANTS` 列表和 case 分支里加一项。参考 `rcv`：用 `RCV_CKPT` 续训，并加 Hydra 覆盖参数。
- Hydra 覆盖参数**不带 `--`**，数值**必须写成浮点数**，例如 `-30.0`，不能写 `-30`。
- `train_variants.sh` 只检查**本机**有没有同名实验在跑。换一台机器启动同一个变体会重复训练，也会新建一个 run 目录。
- 在新机器上如果报找不到 `libGLU.so.1`，脚本会自动把 `/lizekai/xinze/envs/extra_lib` 加进 `LD_LIBRARY_PATH`（rsi5 曾遇到过）。
- 不要用多卡训练：这台机器上多卡 NCCL 会报 illegal memory access，所以改成了每张卡跑一个实验。

### 3.2 查看进度

```bash
cd /lizekai/xinze/code/misc/rl/train
bash monitor.sh            # 进度条、剩余时间、预计完成时间（北京时间）；--all 包括已完成的
bash monitor.sh watch 30   # 每 30 秒刷新
bash monitor.sh tb         # 后台启动 TensorBoard（端口 6006），按提示在本地执行 ssh -N -L 6006:localhost:6006 rsi
bash monitor.sh tb-stop
```

注意：TensorBoard 里的 `Metrics/Rally/player_*_return_rate` **不可靠**。不会接球的模型这一项也约 0.49。判断接发球要用 3.3 节的 `eval_variants.sh`。

### 3.3 评测

```bash
# (a) 批量自对弈评测（官方评测环境），看发球率 / 回球过网率 / 摔倒率
cd /lizekai/xinze/code/misc/rl/tools/compare_fall
bash eval_variants.sh "0 1 2 3 4 5 6 7"                      # 默认 14 个变体，各取倒数第二个 checkpoint
VARIANTS="rcv rcv_fall10" bash eval_variants.sh "0 1"        # 只测部分变体
ITER=20999 VARIANTS="rcv_fall10" bash eval_variants.sh "0"   # 指定轮数

# (b) 与 model_test.pt 对打，两侧都测，录带标注的视频
cd /lizekai/xinze/code/misc/rl/test
bash eval_ckpt.sh                                         # 最新的 run，倒数第二个 checkpoint
bash eval_ckpt.sh ../train/logs/rsl_rl/badmintonlab_game/<run>/model_20500.pt
GPU=2 RALLIES=20 VIDEO=0 bash eval_ckpt.sh <run_dir>      # 可选：GPU、NUM_ENVS、RALLIES、SIDES、VIDEO、OPPONENT
```

- `eval_ckpt.sh` 的输出在 `test/outputs/eval/<run>_it<iter>/`：`summary.txt`（比分和胜率）、`play_side*.log`、`match_side*.mp4`（视频里标了“我们的模型”），以及 `submission/`（导出的模型和 `player_cfg.py`）。
- `eval_variants.sh` 汇总表各列：`touch%` 是接球方拍子碰到球（**不是回球**），`srvNet%` 发球过网，`retNet%` 回球过网，`rcvWon%` 接球方赢，`3hits%` 有 3 次以上有效击球的回合，`hits` 每回合平均有效击球次数。判断会不会接发球看 `retNet%` 和 `rcvWon%`。
- 对 `model_test.pt` 胜率高**不代表会接球**。E0 胜率 92.5%，接发球率却是 0%；现有候选模型胜率 80～90% 也全部来自发球得分。
- 自对弈视频：用 `render.py` 让两侧都用同一个 `policy.pt`，例子见 `test/outputs/eval/<run>_it<iter>/selfplay/`。
- 训练中途也可以评测，只要用别的卡就行。

### 3.4 导出 TorchScript

```bash
cd /lizekai/xinze/code/misc/rl/train
/lizekai/xinze/envs/rl_train/bin/python scripts/rsl_rl/export_jit.py logs/rsl_rl/badmintonlab_game/<run>/model_XXXX.pt -o policy.pt
```

观测归一化已包含在导出的模型里，输入原始 120 维观测，输出 23 维动作。`eval_ckpt.sh` 会自动调用这个脚本。

---

## 4. 做过的实验

方法：PPO（RSL-RL 3.1.2），双方共用一个策略自对弈，50 Hz 控制，23 维关节目标。每组的完整参数见 `Report.md` 第 1～5 节。

| 阶段 | 实验 | 做法 | 结论 |
|---|---|---|---|
| E0 | 第一次训练（`2026-11-21_08-57-36`，15000 轮） | 原始奖励，5 ms × 4 物理步长，没有摔倒终止 | 对 `model_test.pt` 胜率 92.5%，但在评测环境里**发球后 100% 摔倒**，接发球 0% |
| E1～E7 | `base resume fall30 up3 up0 strict resume_fall30` | 改成评测用的物理（1 ms × 20）和规则（发球限高、连击判罚），加摔倒终止，分别调整摔倒惩罚和站立奖励 | **摔倒问题已解决**：发球约 100%，摔倒约 0%，但接发球都 ≤ 1.2% |
| E8～E14 | `rcv rcv_ent rcv_soft rcv_soft_ent rcv_fall10 rcv_slow rcv_scratch` | 从 `resume` 的 model_16000 续训 5000 轮，加强接近球的引导（`interval_approach` −4 / σ 1.0），分别再调整赢球奖励、熵系数、摔倒惩罚和目标球速（`rcv_scratch` 用 `rcv_soft_ent` 的奖励从零训练 6000 轮） | 触球率提到 17～58%，但**回球过网仍为 0%**，详见下表和 `Report.md` 6.7 节 |

各变体的改动是累加的：`rcv_soft_ent` = `rcv` + 赢球奖励 3 + 熵 0.005；`rcv_fall10` 和 `rcv_slow` 在 `rcv_soft_ent` 的基础上分别改摔倒惩罚 −10、目标球速 6。

**E8～E13 的自对弈评测**（model_20500，评测环境，每组约 1200 个回合）：

| 变体 | 接发球率 | 发球率 | 摔倒率 |
|---|---|---|---|
| `rcv_fall10` | **20.1%** | 100% | 0% |
| `rcv` | 19.0% | 100% | 0.5% |
| `rcv_soft` | 16.9% | 100% | 0.2% |
| `rcv_soft_ent` | 5.3% | 100% | 0% |
| `rcv_slow` | 1.4% | 100% | 0% |
| `rcv_ent` | 0.2% | 100% | 0% |

**同一变体不同 checkpoint 的接发球率**：

| 变体 | 17000 | 18500 | 20500 | 20999 |
|---|---|---|---|---|
| `rcv_fall10` | 6.7% | 3.6% | 20.1% | **58.2%** |
| `rcv` | 0.4% | 2.6% | 19.0% | 18.3% |
| `rcv_soft` | 0.5% | 14.1% | 16.9% | 7.9% |

**`rcv_scratch`（从零训练，奖励同 `rcv_soft_ent`）各 checkpoint 的接发球率**（发球率均 ≥ 99.7%，摔倒 0%）：

| 3500 | 4000 | 4500 | 5000 | 5500 | 5999 |
|---|---|---|---|---|---|
| 14.5% | 1.7% | 6.9% | 9.5% | **50.8%** | 42.2% |

**已得出的结论**
- 加强接近球的引导有效：接发球率从约 1% 提到 17～58%。
- **从零训练好于续训**：`rcv_scratch` 和 `rcv_soft_ent` 的奖励完全相同，从零训练 5500 轮达到 50.8%，从 `resume` 续训的只有 5.3%（20500）。以后做新的 reward 实验，建议从零训练 6000 轮（`rcv_scratch` 单卡用了约 17 小时），不要再从 E0/E2 续训。
- 接发球率随训练整体上升，但相邻 checkpoint 之间波动很大，要靠评测挑 checkpoint。
- 熵系数的影响还不清楚：`rcv_ent` 的动作噪声升到约 0.88，几乎不接球；但 `rcv_fall10` 同样用了熵 0.005，却是最好的。
- **以上表格里的“接发球率”只是触球率**：环境把拍子和球的任何接触都算有效击球。用新增的统计重测后，所有模型的回球过网率都是 0%，发球方赢下全部回合（`Report.md` 6.7 节）。
- 每组只有一个随机种子，相差几个百分点不能说明谁更好。

---

## 5. 已知问题与注意事项

- **GPU**：`train.sh` 的注释写着 GPU 3、4 有其他人在用，启动前先看 `nvidia-smi`。之前停掉了 rsi 和 rsi5 上占卡的 `gpu_keeper`，rsi1、rsi2 上的没动。
- **不要比较 `Train/mean_reward`**：各变体的奖励权重不同，这个数值不可比。
- **E0 和 E1 以后的实验不能只归因于奖励**：物理步长、规则和执行器延迟等都变了，见 `Report.md` 第 3 节。
- **`eval_variants.sh` 默认取倒数第二个 checkpoint**，因为最新的可能还没写完。训练结束后想测最终模型，要用 `ITER=` 指定。
- **在 rsi 共享盘上用 ssh heredoc 写文件可能会卡住**，可以先本地写好再 scp。
- **rsi5 上 `eval_ckpt.sh` 会卡住**（2026-11-29）：`play.py` 启动约 20 秒后日志不再更新，GPU 利用率 0%，进程占满一个 CPU 核，换卡也一样。原因未查明。对 `model_test.pt` 的评测请在 rsi 上跑。
- **启动评测前也要看 `nvidia-smi`**：rsi、rsi5 上常有别人的任务（如 rsi5 的 GPU 3、4，rsi 的 GPU 5～7），只用空闲的卡。
- 根目录有未提交的改动（`.gitignore`、`tools/compare_fall/eval_variants.sh`），提交前先确认。
