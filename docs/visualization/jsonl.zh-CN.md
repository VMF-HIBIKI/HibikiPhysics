# 读取可视化采集文件

[English](jsonl.md) | **简体中文**

在安装包示例的构建目录运行 `hibiki_visualization_example capture.jsonl`。提供路径时，程序以二进制模式新建或截断文件；省略路径时，相同记录写入标准输出。示例建立两个 World，记录 World 1 的初始边界及半秒步进后的边界。球体的 x 坐标由 10 m 增至 11 m。[示例源码](../../examples/install-consumer/Visualization.cpp)

## 采集边界

宿主在能力配置中为 `VisualizationSinkSlot()` 注册提供者，构建作用域时声明该槽，并调用一次 `SetScene`。同步批处理结束后，每个采样 World 只读一次状态，用其中的时钟、已接受步数和各实体的完整位姿构建帧。拒绝步可在保留的边界上附带报告中的诊断。不同 World 可拥有独立时钟，同一边界允许重复采样。

`All()` 选择全部 World，`Only({2, 0})` 选择两个索引，记录顺序沿用提交顺序。Submit 校验每个帧，并返回该帧是否已送达提供者。宿主串行调用和查询同一实例。内存提供者在所选 World 间共享帧数上限，保留最新帧并报告淘汰数。`Clear()` 清空帧、重置计数并保留已登记场景。

用 `Add` 或 `Replace` 选择 `MemoryVisualizationPlugin` 或 `JsonlVisualizationPlugin`。作用域按需调用工厂创建独立实例。JSONL 工厂接收创建独立目标流的函数，文件打开模式为 `std::ios::binary | std::ios::out | std::ios::trunc`。借用的提供者和外部流必须覆盖作用域的生存期。自定义提供者继承 `VisualizationSink`，在回调期间同步读取参数。

## JSONL 第 1 版

逐行读取以 LF 结尾的完整 UTF-8 记录，每行一个对象。检查每条记录的整数 `version`，遇到不支持的版本应报告错误，额外键可忽略。首行的 `type` 为 `scene`，随后是按提交顺序排列的 `frame`。每行写入后刷新。I/O 失败可能留下残缺尾行，实例随即停止接受写入。修复目标后需重新开始一次采集。

```jsonl
{"version":1,"type":"scene","world_count":"2","entities":["ball"],"geometry":[{"id":"ball.surface","entity":"ball","local":{"p":[0,0,0],"q":[0,0,0,1]},"shape":{"kind":"sphere","radius":0.5}}]}
{"version":1,"type":"frame","world":"1","time":0.25,"accepted_steps":"1","poses":[{"entity":"ball","pose":{"p":[1,0,0],"q":[0,0,0,1]}}],"contacts":null,"events":[]}
```

- 场景中，实体 ID 和几何 ID 分别唯一，均为 UTF-8 字符串。每项几何引用一个实体，一个实体可挂多项几何。
- 帧携带 World 索引、以秒计的时间、已接受步数、各实体位姿、接触及事件。`world_count`、`world`、`accepted_steps` 均以无符号十进制字符串表达，以保留整数精度。网格索引从零开始，写作 JSON 整数。
- 变换包含以米为单位的位置 `p` 和按 xyzw 排列的右手单位四元数 `q`。按实体 ID 关联几何和位姿，先施加局部变换，按 `worldFromGeometry = worldFromEntity * entityFromGeometry` 求得世界系几何。显示偏移由查看器处理。
- `sphere` 写入 `radius`，`box` 写入 `half_extents`。`plane` 对应局部 z = 0、法向 +Z，`half_space` 对应闭区域 z ≤ 0。`capsule` 和 `cylinder` 均沿局部 Z 轴展开且具有 `radius`，前者写入 `half_cylinder_length`，后者写入 `half_height`。所有长度均为米。`triangle_mesh` 的 `vertices` 是局部 xyz 顶点，`faces` 中的三元索引保留原绕序。
- `contacts: null` 表示未采样，空数组表示已采样且无接触。每项引用 `entity_a` 和 `entity_b`。世界系见证点 `point` 位于 A，单位法向 `normal` 从 B 指向 A 所在一侧。有符号间隙 `gap` 以米计，负值表示穿透。可选的 `tangent_force` 是施加在 A 上的世界系切向力，单位为牛顿。可选的 `state` 记录接触状态名。缺省项各自写为 null。
- 事件继承帧边界，含 `source`、`code`、`message` 和指标数组。代码和指标的含义由来源插件定义。每个指标给出事件内唯一的 `name`、显式 `unit`（无量纲用 `1`）和有限数值 `value`。

写入器保留数组顺序，生成紧凑的 JSON。有限双精度数使用通用格式，精度为 17 位有效数字。正零和负零均写作 `0`。指数使用小写 `e`，省略正号和前导零。文本保留 UTF-8 原字节，双引号、反斜线和控制字符按 JSON 规则转义。换行、回车和制表符使用短转义，其余低于 U+0020 的字符用四位小写十六进制转义。

独立读取程序同时校验上述最小样本的原始字节和双 World 示例。[Python 消费端](../../tests/install-consumer/visualization_roundtrip.py)
