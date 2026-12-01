# 本地 Python 实验

[English](python-experiments.md) | **简体中文**

在仓库根目录使用[已准备的 Windows 环境](environment/prepare.zh-CN.md)安装原生桥接库并运行无界面实验。

```powershell
./scripts/dev.ps1 configure -Preset windows-relwithdebinfo
./scripts/dev.ps1 build -Preset windows-relwithdebinfo
$tools = Get-Content .local/environment.json -Raw | ConvertFrom-Json
& $tools.paths.cmake --install build/windows-relwithdebinfo
./.venv/Scripts/python -m hibiki_physics list
./.venv/Scripts/python -m hibiki_physics run reference-motion --scheduler work-stealing --workers 2 --worlds 4 --steps 8 --dt 0.01 --output artifacts/m5/batch.json
./.venv/Scripts/python -m hibiki_physics run rigid-free-fall --output artifacts/m5/fall.json
./.venv/Scripts/python -m hibiki_physics run --config artifacts/m5/batch.json --output artifacts/m5/repeat.json
./.venv/Scripts/python -m hibiki_physics run --config artifacts/m5/batch.json --extract-world 2 --output artifacts/m5/world2.json
```

Python 包在首次调用原生接口时加载已安装的 RelWithDebInfo 库。可将 `HIBIKI_PHYSICS_LIBRARY` 设为其他构建的库文件绝对路径。独立的 x64 CMake 构建需启用 `HIBIKI_BUILD_C_API`。ASan 构建使用匹配的原生宿主运行。

```python
from hibiki_physics import MOTION_SCALE, SceneConfig, StepBy, WorldConfig, compile_scene

config = SceneConfig(worlds=(WorldConfig(), WorldConfig(velocity_scale=-1)), enabled_inputs=(MOTION_SCALE,))
with compile_scene(config) as scene:
    receipt = scene.submit_input(0, MOTION_SCALE, 2.0)
    assert receipt.diagnostic is None
    reports = scene.advance_batch([1, 0], StepBy(0.25))
    print(reports[0].world, scene.read_state(0).positions)
```

报告使用 UTF-8 JSON。可将整份报告或其中的 `config` 对象交给 `run --config`，命令行显式参数优先。尝试序号和 World 索引从零开始。`inputs` 指定在某次尝试之前提交的标量输入，`selection` 指定有序的 World 子集。World 下一次接受步进时消耗已成功提交的输入。单独提取的 World 会在配置中保留原始索引。

参考点实验按配置速度和各 World 缩放校验每个点的位置。自由落体实验校验一个刚体在恒定重力和外力下的离散位置和速度。位置采用以米计量的世界系质心坐标，姿态采用 XYZW 四元数，惯量为质心处机体系中的行主序矩阵，单位为 kg m²。报告包含实际库文件哈希、构建参数、原始诊断、状态和容差。相同构建的重复运行可比较物理状态等确定性字段。通过验证返回 0，执行、性质或输出失败返回 1，命令或配置错误返回 2。
