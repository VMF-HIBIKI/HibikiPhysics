# Reading a visualization capture

**English** | [简体中文](jsonl.zh-CN.md)

Run `hibiki_visualization_example capture.jsonl` from the installed-package example build. The optional path selects a new binary file opened with truncation. Without a path the program prints the same records to stdout. The two-World example records World 1 before and after a half-second step. Its ball moves from x = 10 m to x = 11 m. [Example source](../../examples/install-consumer/Visualization.cpp)

## Capturing a boundary

Register a provider for `VisualizationSinkSlot()` in the host's capability configuration and declare the slot when building the scope. Call `SetScene` once. After a synchronous batch completes, read each sampled World's state once and submit a frame containing its clock, accepted step count and one pose for every scene entity. A rejected step can contribute its report diagnostic at the retained boundary. Different Worlds may have different times. Repeated observations of the same boundary are valid.

`All()` accepts all Worlds. `Only({2, 0})` accepts those indices in submission order. Submit validates every frame and returns whether it reached the provider. Serialize all calls and reads on the same sink. The bounded memory provider keeps the most recent frames across selected Worlds and exposes the eviction count. `Clear()` resets frames and count and retains the scene.

Choose `MemoryVisualizationPlugin` or `JsonlVisualizationPlugin` with `Add` or `Replace`. Each requested factory creates a fresh sink for its scope. A JSONL factory takes an opener that supplies a fresh stream and destination. Open files with `std::ios::binary | std::ios::out | std::ios::trunc`. A borrowed sink and its external stream must outlive the scope. Custom providers derive from `VisualizationSink` and consume the callback arguments synchronously.

## JSONL version 1

Read complete LF-terminated UTF-8 lines, one object per line. Check the integer `version` on each record and report unsupported versions. Readers may ignore extra keys. The first record has `type` equal to `scene`. Following `frame` records appear in submission order. The writer flushes each line. An I/O error can leave a partial final record and disables subsequent writes on that sink. Start a fresh capture after repairing the destination.

```jsonl
{"version":1,"type":"scene","world_count":"2","entities":["ball"],"geometry":[{"id":"ball.surface","entity":"ball","local":{"p":[0,0,0],"q":[0,0,0,1]},"shape":{"kind":"sphere","radius":0.5}}]}
{"version":1,"type":"frame","world":"1","time":0.25,"accepted_steps":"1","poses":[{"entity":"ball","pose":{"p":[1,0,0],"q":[0,0,0,1]}}],"contacts":null,"events":[]}
```

- The scene's unique entity IDs and geometry IDs are UTF-8 strings. Each geometry names its entity. Several geometries can use the same entity.
- A frame gives the World index, time in seconds, accepted steps, entity poses, contacts and events. Parse `world_count`, `world` and `accepted_steps` as unsigned decimal strings to preserve integer precision. Mesh indices are zero-based JSON integers.
- A transform contains position `p` in metres and a right-handed unit quaternion `q` in xyzw order. Join poses and geometry by entity ID. Compute `worldFromGeometry = worldFromEntity * entityFromGeometry`, applying the local transform first. Display offsets belong to the viewer.
- Sphere stores `radius`, box stores `half_extents`. Plane is local z = 0 with normal +Z and half-space is z ≤ 0. Their kinds are `sphere`, `box`, `plane`, and `half_space`. Capsule and cylinder are aligned with local Z. Both store `radius`, with `half_cylinder_length` for `capsule` and `half_height` for `cylinder`. All lengths are metres. A `triangle_mesh` stores local xyz `vertices` and triangular index triples in `faces`, preserving winding.
- `contacts: null` means the host skipped contact sampling. An empty array means zero measured contacts. Each entry names `entity_a` and `entity_b`. The world-space `point` lies on A. The unit `normal` points from B toward A. The signed `gap` is in metres, negative for penetration. Optional `tangent_force` is a world-space force on A in newtons. An optional `state` names the contact regime. Each absent field is encoded as null.
- Each event inherits the frame boundary and carries `source`, `code`, `message` and an array of metrics. The source plugin defines each code and metric. Each metric has a unique `name` within the event, an explicit `unit` (use `1` for dimensionless values) and a finite numeric `value`.

The writer preserves array order and emits compact JSON. Finite doubles use general format with 17 significant digits of precision. Both signs of zero encode as `0`. Exponents use lowercase `e` with no plus sign or leading zeros. UTF-8 text is preserved, with JSON escapes for quotes, backslashes and control characters. Newline, carriage return and tab use short escapes. Other characters below U+0020 use four lowercase hex digits.

The independent reader checks both the byte-level minimal sample above and the two-World example. [Python consumer](../../tests/install-consumer/visualization_roundtrip.py)
