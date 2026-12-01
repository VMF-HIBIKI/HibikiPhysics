# 多 World 场景中的自由刚体

[English](free-rigid-worlds.md) | **简体中文**

`CompileFreeRigidScene` 按索引复制每个 World 的 `FreeRigidWorldConfig`。每个刚体的质量、局部质心、体坐标系下关于质心的惯量、重力和 Newton 预算在编译时固定。初态接收世界系质心位姿、线速度及角速度。若建模原点在 x，主动旋转为 R，则世界质心为 x + R · localCOM。从零时刻起，`ReadState(i).mPositions[0]` 和 `ReadFreeRigidState(scene, i).GetComPose().GetPosition()` 均返回最近接受的质心位置。刚体读口还提供姿态、线速度和离散角速度。[安装消费示例](../../examples/install-consumer/FreeRigidWorlds.cpp)

在 `RuntimeConfig` 中启用所需的世界系外力分量（N，重力另计）和关于质心的世界系力矩分量（N·m）。在边界逐项提交并检查 `InputResult`。合法输入覆盖该分量的待用值。每个 World 成功推进一次后会消耗全部待用输入。恒载需在下一边界重新提交。未设置的分量取零。跳过 World、目标时间等于当前时间、步进遭拒均保留待用值。

每个选中的 World 以自己的实际步长调用一次 `SolveFreeRigidStep`。数值拒绝的报告含操作名、稳定错误码、起始时间及已接受步数。该 World 的位姿、速度和时钟保持原值，同批成功项正常推进。调用方可保留原载重试，也可先覆盖部分分量。对同一场景的外部调用需串行安排。

## 回放与测量

实验独立编译八个单 World 基准，同时构建三个八 World 场景。调度器分别为顺序调度和总执行者数为一、四的工作窃取调度，执行者数含调用线程。启用全部六个通道，以物理 World 编号产生相同的确定性输入。128 轮请求覆盖有序全批、按 `{2, 0}` 顺序选取的子集、成功与拒绝混合的批次，以及从各自时钟推进到 2 s 的共同目标。每轮核对返回顺序、时间、步数、诊断和两种质心读口。[World 定义、载荷与请求顺序](../../tests/dynamics/FreeRigidSceneTests.cpp)

每轮将每个批次 World 与其独立单体基准逐分量比较 binary64 位模式，核对原始 XYZW 四元数、两种质心读口、线速度、体角速度、世界角速度和时间，包含零的符号位。另逐项统计所有 World、所有边界的最大分量绝对差。姿态取四元数 q 和 −q 两种配对的较小误差。在五个 Windows 预设各自的回放中，三个调度器相对单体基准的质心（m）、姿态（单位四元数）、世界线速度（m/s）、体角速度及世界角速度（rad/s）最大误差均为 **0**，门限为 1e−15。各项首次取得最大值的位置均为第 0 轮的 World 0。每个调度器处理 832 个选中请求，其中 World 0 有 10 次预期拒绝。八个 World 最终均到达 2 s。此指标比较同一二进制的不同执行方式。[实测结果与回放参数](free-rigid-worlds-results.json)

三个独立回滚实验均从静止单位球惯量刚体开始。零迭代预算下，用零覆盖失败的力矩，重试仍能消费先前提交的力。轴向力矩为 4.5 N·m、步长为 1 s 且回溯与阻尼预算均为零时，线搜索失败。改用 1/64 s 后原力矩生效，再下一步与零矩求解一致。空推进后以 1e−200 s 尝试推进，在准备阶段数值失败，下一次正常步长成功使用保留的力。测试逐分量比较拒绝边界和接受后的状态。结果文件还保留 M2-a 的有限差分、解析轨迹及 RK4 加密实测值。[数值核参考实验](../../tests/dynamics/FreeRigidTrajectoryTests.cpp)

在已准备的 Windows 工作区中用 PowerShell 执行以下命令。验证脚本在 `artifacts/environment` 中保存各预设的构建、测试、安装和独立消费端日志。最后一条命令将求解器指标及每个选中请求的轮次、World、提交时间、已接受步数与结果写入 GTest XML。

```powershell
./scripts/environment/VerifyCpp.ps1 -Presets @('windows-debug','windows-relwithdebinfo','windows-release','windows-asan','windows-msvc')
python scripts/environment/check_example_types.py
./scripts/dev.ps1 check
./build/windows-debug/tests/dynamics/hibiki_free_rigid_tests.exe --gtest_output=xml:artifacts/environment/m2b-dynamics.xml
```
