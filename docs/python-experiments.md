# Local Python experiments

**English** | [简体中文](python-experiments.zh-CN.md)

From the repository root, use the [prepared Windows environment](environment/prepare.md) to install the native bridge and run a headless experiment.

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

The package loads the installed RelWithDebInfo library on first use. Set `HIBIKI_PHYSICS_LIBRARY` to an absolute library filename to select another build. For a standalone x64 CMake build, enable `HIBIKI_BUILD_C_API`. Use a matching native host for ASan builds.

```python
from hibiki_physics import MOTION_SCALE, SceneConfig, StepBy, WorldConfig, compile_scene

config = SceneConfig(worlds=(WorldConfig(), WorldConfig(velocity_scale=-1)), enabled_inputs=(MOTION_SCALE,))
with compile_scene(config) as scene:
    receipt = scene.submit_input(0, MOTION_SCALE, 2.0)
    assert receipt.diagnostic is None
    reports = scene.advance_batch([1, 0], StepBy(0.25))
    print(reports[0].world, scene.read_state(0).positions)
```

Reports use UTF-8 JSON. Pass a report or its `config` object to `run --config`. Explicit flags override file settings. Attempts and World indices start at zero. Edit `inputs` to schedule scalar submissions before an attempt, and set `selection` to an ordered subset. A successful input is consumed when that World next accepts a step. An extracted run records the original World index in its configuration.

Reference motion checks each point against the configured velocity and each World's scale. Free fall checks the discrete position and velocity of one rigid body under constant gravity and external force. Positions are world COM coordinates in metres, orientation uses XYZW, and inertia is a row-major body-frame tensor about the COM in kg m². The report includes the actual library hash, build settings, raw diagnostics, states and tolerances. Compare deterministic fields across runs of the same build. The exit codes are 0 for a passing run, 1 for execution, property or output failure, and 2 for invalid arguments or configuration.
