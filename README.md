# Isaac Lab 开发环境安装

本文使用 **Linux x86_64（Ubuntu 22.04/24.04）+ uv + Isaac Sim pip 包 + Isaac Lab 源码**，固定以下版本：

| 组件 | 版本 |
| --- | --- |
| Python | 3.11 |
| Isaac Sim | 5.1.0 |
| Isaac Lab | v2.3.2 |
| PyTorch | 2.7.0（cu128） |
| torchvision | 0.22.0 |

以下命令按顺序在 Bash 中执行。先安装 uv（`curl -LsSf https://astral.sh/uv/install.sh | sh`），确认 `uv --version` 可用。Isaac Lab v2.3.2 的 `isaaclab.sh` 原生支持 uv 虚拟环境：检测到 uv 创建的 venv 时内部改用 `uv pip install`。本文不适用于 ARM：该版本 Lab 的安装脚本在 ARM 上会选择另一组 Torch 版本。

## 1. 检查主机和安装系统依赖

需要支持 RTX 的 NVIDIA GPU 及兼容 Isaac Sim 5.1 的驱动。无窗口运行仍需要 GPU 和图形驱动；`nvidia-smi` 正常也不能单独证明 Vulkan/RTX 可用。具体硬件、驱动要求见 [Isaac Sim 5.1 系统要求](https://docs.isaacsim.omniverse.nvidia.com/5.1.0/installation/requirements.html)。

```bash
uname -m                 # 应为 x86_64
ldd --version            # pip 安装要求 glibc >= 2.35
nvidia-smi

sudo apt-get update
sudo apt-get install -y --no-install-recommends \
  build-essential cmake ninja-build git git-lfs pkg-config \
  curl ca-certificates unzip \
  libgl1 libglu1-mesa libegl1 libglib2.0-0 libgomp1 libvulkan1 vulkan-tools \
  libx11-6 libxext6 libxrender1 libxi6 libxrandr2 libxtst6 libsm6

git lfs install
cmake --version
gcc --version
```

`build-essential` 提供 gcc/g++ 和 make，CMake/Ninja 用于构建原生扩展。先安装这些工具，再执行 Lab 安装脚本，避免中途缺工具。共享服务器上没有 sudo 时，请管理员安装系统依赖；CMake/Ninja 也可通过下一步的 `uv pip` 安装，但不能代替主机驱动、系统图形库和完整编译工具链。

## 2. 创建并激活 uv 环境

在项目根目录执行（venv 位于 `./.venv`，已被 `.gitignore` 忽略）：

```bash
export UV_CACHE_DIR="/lizekai/.cache/uv"

uv venv --python 3.11 --seed .venv   # --seed 同时装入 pip，便于兼容只认 pip 的工具
source .venv/bin/activate
uv pip install cmake ninja
uv pip install "setuptools<81" "wheel<0.46" "packaging<24"

# flatdict 4.0.1 仍使用 pkg_resources；构建隔离环境也必须限制 setuptools
cat > build-constraints-isaac.txt <<BUILD
setuptools<81
wheel<0.46
BUILD
export UV_BUILD_CONSTRAINT="$PWD/build-constraints-isaac.txt"
export PIP_BUILD_CONSTRAINT="$UV_BUILD_CONSTRAINT"
which python
python --version
command -v cmake
cmake --version
```

后续每次打开终端都先在项目根目录执行 `source .venv/bin/activate`。Python 路径应指向 `.venv/bin/python`。uv 环境下统一使用 `uv pip`，不要使用 `sudo pip`。

## 3. 设置版本约束并安装 Torch

先在当前项目根目录执行。约束文件使用绝对路径，让 Lab 脚本内部的 pip 调用也遵守版本限制；依赖不兼容时会报冲突，避免悄悄升级 Torch。

```bash
cat > constraints-isaac.txt <<'PINS'
torch==2.7.0
torchvision==0.22.0
torchaudio==2.7.0
isaacsim==5.1.0
PINS
export UV_CONSTRAINT="$PWD/constraints-isaac.txt"
export PIP_CONSTRAINT="$UV_CONSTRAINT"

uv pip install torch==2.7.0 torchvision==0.22.0 torchaudio==2.7.0 --index-url https://download.pytorch.org/whl/cu128
```

Torch wheel 自带所需 CUDA 运行库，正常安装无需额外安装 `cudatoolkit` 或系统 CUDA Toolkit；驱动必须兼容。`nvidia-smi` 中的 CUDA Version 表示驱动支持能力，不等同于 Torch 自带的 CUDA 版本。只有另外编译需要 nvcc 的 CUDA 扩展时，才需单独配置 Toolkit。

## 4. 安装 Isaac Sim 5.1.0

```bash
uv pip install "isaacsim[all,extscache]==5.1.0" --extra-index-url https://pypi.nvidia.com --index-strategy unsafe-best-match
```

下载体积较大，需预留足够磁盘空间，并能访问 PyPI、NVIDIA 包索引以及后续资产下载服务。`extscache` 提供扩展缓存，但不包含所有仿真资产。

首次启动会要求阅读并接受 NVIDIA EULA，按终端提示处理。需要无人值守运行时，在阅读并同意许可后，可在当前终端设置 `export OMNI_KIT_ACCEPT_EULA=YES`。

## 5. 安装 Isaac Lab v2.3.2

本项目已有 `IsaacLab/` 目录。先在项目根目录检查版本：

```bash
git -C IsaacLab describe --tags --exact-match
# 预期：v2.3.2
```

仅当没有该目录时，才克隆：

```bash
git clone --branch v2.3.2 --depth 1 https://github.com/isaac-sim/IsaacLab.git
```

已有目录版本不符时，先检查并保存其中的本地修改，再自行切换到 v2.3.2，不要覆盖工作目录。

```bash
cd IsaacLab
bash isaaclab.sh --install
```

不带框架参数会安装全部支持的训练框架，包含通过 Git 下载的依赖，因此需要可访问 GitHub。若只使用 RSL-RL，可将上一条替换为 `bash isaaclab.sh --install rsl_rl`，减少可选依赖。官方 v2.3.2 脚本会在 x86_64 上检查并安装 Torch 2.7.0/cu128。

torchaudio 不是 Lab 必需依赖。如果业务需要音频功能，在 Lab 安装完成后再安装（脚本修复 Torch 时可能卸载它）：

```bash
uv pip install torchaudio==2.7.0 \
  --index-url https://download.pytorch.org/whl/cu128
```

如果换终端继续安装，先激活环境，并重新设置 `UV_CONSTRAINT`/`PIP_CONSTRAINT` 为项目根目录中 `constraints-isaac.txt` 的绝对路径。

## 6. 验证安装

在 `IsaacLab/` 目录、已激活的 `.venv` 环境执行：

```bash
uv pip check
python - <<'PY'
from importlib.metadata import version
import torch
for name in ('isaacsim', 'isaaclab', 'torch', 'torchvision'):
    print(name, version(name))
# assert version('isaacsim') == '5.1.0'
# Lab 发布 tag 为 v2.3.2，但源码内部 isaaclab 包版本为 0.54.2
assert version('isaaclab') == '0.54.2'
assert torch.__version__.split('+')[0] == '2.7.0'
assert torch.version.cuda == '12.8'
assert torch.cuda.is_available(), 'CUDA 不可用，请检查 GPU、驱动或容器 GPU 映射'
print(torch.cuda.get_device_name(0))
print(torch.ones(1, device='cuda'))
PY

# 无窗口启动验证；看到仿真正常运行后用 Ctrl+C 退出
bash isaaclab.sh -p scripts/tutorials/00_sim/create_empty.py --headless

# 可选：短训练验证（需要此前安装 rsl_rl 或全部框架）
bash isaaclab.sh -p scripts/reinforcement_learning/rsl_rl/train.py \
  --task Isaac-Cartpole-v0 --headless --num_envs 64 --max_iterations 2
```

首次启动可能需要编译着色器和下载资产，耗时通常长于后续启动。桌面环境想查看窗口，可去掉 `--headless`；服务器使用无窗口模式。

## 7. 安装 badminton

```bash
git clone -b main git@github.com:ailab-pku/BadmintonLab-Game.git
mv -i BadmintonLab-Game train

git clone -b play git@github.com:ailab-pku/BadmintonLab-Game.git
mv -i BadmintonLab-Game test

cd train
uv pip install -e source/badmintonlab_game

# 在另一个环境中
cd test
uv pip install -e source/badmintonlab_game
```

## 常见问题

| 现象 | 检查与处理 |
| --- | --- |
| `cmake: command not found` | 激活 `.venv` 后执行 `uv pip install cmake ninja`，用 `command -v cmake` 验证；重新运行安装命令。 |
| 缺 gcc/g++、make 或构建扩展失败 | 安装第 1 步的 `build-essential`；查找日志中最早的编译错误，最后的 `Failed building wheel` 只是结果。 |
| 找不到 Isaac Sim 对应 wheel | 检查 Python 3.11、x86_64、glibc >= 2.35、pip 版本和 NVIDIA 索引是否可访问。不要改用其他 Python 版本尝试。 |
| Torch 被升级、装成 CPU 版 | 检查 `UV_CONSTRAINT`；重新执行第 3 步的 cu128 安装命令，必要时加 `--force-reinstall`，再运行第 6 步。 |
| `ResolutionImpossible` | 查看冲突包与固定版本的关系；若来自不使用的训练框架，可改用所需框架的安装参数。不要直接去掉 Torch 约束。 |
| `libGLU.so.1` 缺失 | 安装系统包 `sudo apt-get install -y libglu1-mesa`，然后重新启动仿真。该库是 Iray 的依赖，headless 启动也可能加载它。 |
| `libGL.so.1`、`libEGL.so.1` 缺失 | 安装第 1 步图形库；容器还需由宿主机正确挂载 NVIDIA 驱动和图形能力。 |
| CUDA 不可用、Vulkan/RTX 初始化失败 | 检查 `nvidia-smi`、GPU 型号、驱动兼容性和 `vulkaninfo --summary`；headless 仍依赖正确的 GPU 驱动。 |
| `omni` / `carb` 导入错误 | 确认环境与安装路径；自定义仿真脚本应先创建 `AppLauncher` / `SimulationApp`，再导入依赖 Kit 的模块。 |
| 下载超时或资产加载失败 | 分别检查 NVIDIA 索引、GitHub 和日志中的资产 URL 网络连通性；包安装成功不代表资产已缓存。 |
| `uv pip check` 报冲突 | 根据具体包处理；不要将存在依赖冲突的环境视为安装成功。 |

## 官方参考

- [Isaac Lab 2.3：Isaac Sim pip + Lab 源码安装](https://docs.nvidia.com/isaaclab/2.3/isaac-lab/local-installation/installation-using-isaac-sim-pip-package)
- [Isaac Lab v2.3.2 pip 安装与 Torch 版本](https://isaac-sim.github.io/IsaacLab/v2.3.2/source/setup/installation/isaaclab_pip_installation.html)
- [Isaac Sim 5.1 Python 环境安装](https://docs.isaacsim.omniverse.nvidia.com/5.1.0/installation/install_python.html)

本文提供安装与排障步骤；修改文档时未实际安装整套环境或执行 GPU 仿真，需以第 6 步在目标机器上的结果为准。

## 当前环境已复现的问题（2026-11-14）

在原 conda `rl` 环境中通过 `pip install --dry-run -e ./IsaacLab/source/isaaclab` 复现：
`flatdict==4.0.1` 构建报 `ModuleNotFoundError: No module named 'pkg_resources'`。
这会阻断 isaaclab 核心包安装。仅降低环境内 setuptools 不够，pip 的隔离构建环境也要通过上面的 `PIP_BUILD_CONSTRAINT` 限制。不要用全局 `--no-deps` 绕过。

此外，`pip check` 已发现 click、idna、psutil、typing-extensions 偏离 Isaac Sim 的固定版本，以及 wheel 与 Lab 的 `packaging<24` 冲突。可先修复这些已确认的冲突：

```bash
source .venv/bin/activate
uv pip install "setuptools<81" "wheel<0.46" "packaging<24" \
  click==8.1.7 idna==3.10 psutil==5.9.8 typing-extensions==4.12.2
```

**尚有上游元数据的硬冲突**：本地 v2.3.2 的 isaaclab 要求 `starlette==0.49.1`，
而 Isaac Sim 5.1.0.0 固定 `fastapi==0.115.7`，该 FastAPI 要求 `starlette>=0.40,<0.46`。
因此这份源码和 Sim 的声明依赖无法全部同时满足；修复构建问题并不代表 `pip check` 能通过。
不要直接升级 FastAPI 或降级 Starlette 后声称原版组合已完全兼容；这需要选择上游修复方案，或明确接受并验证本地依赖补丁。

Lab 安装脚本逐个调用 pip，核心包失败后仍可能继续安装训练框架，因此日志最后显示成功不能证明核心包已装好。
换终端继续时也需要重新导出 `UV_BUILD_CONSTRAINT`/`PIP_BUILD_CONSTRAINT` 的绝对路径。
