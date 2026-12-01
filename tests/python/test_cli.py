import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any

import pytest

from hibiki_physics import Scene
from hibiki_physics._config import normalize
from hibiki_physics.experiments import REGISTRY, run

ROOT = Path(__file__).resolve().parents[2]


def cli(*args: str | Path, expected: int = 0, library: Path | None = None):
    env = os.environ.copy()
    if library is not None:
        env["HIBIKI_PHYSICS_LIBRARY"] = str(library)
    result = subprocess.run(
        [sys.executable, "-m", "hibiki_physics", *args], cwd=ROOT, env=env, text=True, capture_output=True, timeout=60
    )
    assert result.returncode == expected, result.stderr + result.stdout
    return result


def read(path: Path):
    return json.loads(path.read_text(encoding="utf-8"))


def test_list_and_help_without_library(tmp_path):
    missing = tmp_path / "absent.dll"
    assert cli("list", library=missing).stdout.splitlines() == ["reference-motion", "rigid-free-fall"]
    assert "--config" in cli("run", "--help", library=missing).stdout
    out = tmp_path / "failure.json"
    cli("run", "reference-motion", "--output", out, library=missing, expected=1)
    r = read(out)
    assert not r["summary"]["passed"] and r["error"]["stage"] == "initialize"
    assert str(missing) in r["error"]["message"] and "ABI v1" in r["error"]["message"]


def test_wrong_major_dll(tmp_path):
    # Build a real incompatible library with only the version probe exported.
    cmake = shutil.which("cmake")
    options = []
    if os.name == "nt":
        cmake = read(ROOT / ".local/environment.json")["paths"]["cmake"]
        options = ["-G", "Ninja", f"-DCMAKE_TOOLCHAIN_FILE={ROOT}/cmake/toolchains/windows.cmake"]
    assert cmake
    (tmp_path / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.20)\nproject(test LANGUAGES CXX)\n"
        "add_library(wrong SHARED version.cpp)\nset_target_properties(wrong PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)\n"
    )
    (tmp_path / "version.cpp").write_text('extern "C" unsigned hibiki_v1_abi_version() { return 0x20000; }\n')
    build = tmp_path / "build"
    subprocess.run([cmake, "-S", tmp_path, "-B", build, *options], check=True, capture_output=True)
    subprocess.run([cmake, "--build", build], check=True, capture_output=True)
    lib = next(p for p in build.rglob("*wrong*") if p.suffix in (".so", ".dylib", ".dll"))
    out = tmp_path / "abi.json"
    cli("run", "rigid-free-fall", "--output", out, library=lib, expected=1)
    assert "unsupported ABI 0x00020000" in read(out)["error"]["message"]


def test_batch_archive_replay_and_extract(tmp_path):
    out = tmp_path / "results" / "batch.json"
    cli(
        "run",
        "reference-motion",
        "--worlds",
        "4",
        "--scheduler",
        "work-stealing",
        "--dt",
        "0.125",
        "--steps",
        "3",
        "--output",
        out,
    )
    r = read(out)
    assert r["schema_version"] == 1 and r["experiment"] == {"id": "reference-motion", "revision": 1}
    assert r["composition"]["requested_workers"] == 2 and len(r["initial_states"]) == 4
    assert (
        r["environment"]["native"]["sha256"]
        == hashlib.sha256(Path(r["environment"]["native"]["library"]).read_bytes()).hexdigest()
    )
    assert r["summary"]["accepted"] == 12 and r["summary"]["passed"]
    assert r["attempts"][0]["inputs"][0]["result"]["diagnostic"] is None
    replay = tmp_path / "again.json"
    cli("run", "--config", out, "--output", replay)
    other = read(replay)
    for key in ("config", "composition", "initial_states", "attempts", "final_states"):
        assert other[key] == r[key]
    cli("run", "--config", out, "--steps", "2", "--output", replay)
    assert read(replay)["attempts"] == r["attempts"][:2]

    config = r["config"]
    config["selection"] = [2, 0]
    config["inputs"] = [dict(config["inputs"][0], world=2, attempt=1)]
    source = tmp_path / "config.json"
    source.write_text(json.dumps(config))
    cli("run", "--config", source, "--output", out)
    r = read(out)
    assert [v["world"] for v in r["attempts"][0]["results"]] == [2, 0]
    cli("run", "--config", out, "--extract-world", "2", "--output", replay)
    single = read(replay)
    assert single["config"]["worlds"][0]["original_world"] == 2
    assert single["config"]["inputs"][0]["world"] == 0
    for a, b in zip(r["attempts"], single["attempts"], strict=True):
        assert dict(a["states"][2], world=0) == b["states"][0]


def test_fall_and_failed_batch(tmp_path):
    out = tmp_path / "out.json"
    cli("run", "rigid-free-fall", "--output", out)
    r = read(out)
    assert r["composition"]["solver"] == "SolveFreeRigidStep" and r["summary"]["passed"]
    assert r["attempts"][-1]["results"][0]["status"] == "Converged"
    assert r["final_states"][0]["position"][2] == pytest.approx(-9.81 * 0.01**2 * 8 * 9 / 2)
    obj = dict(
        config_version=1,
        experiment="reference-motion",
        steps=3,
        dt=1,
        inputs=[],
        reference_velocities=[[1e308, 0, 0]],
        worlds=[{"initial_positions": [[0, 0, 0]], "velocity_scale": 0}, {"initial_positions": [[0, 0, 0]]}],
    )
    source = tmp_path / "config.json"
    source.write_text(json.dumps(obj))
    cli("run", "--config", source, "--output", out, expected=1)
    r = read(out)
    assert r["summary"]["stop_reason"] == "world_rejected" and len(r["attempts"]) == 2
    assert [v["status"] for v in r["attempts"][-1]["results"]] == ["Accepted", "Rejected"]
    assert r["attempts"][-1]["results"][1]["diagnostic"]["code"] == "world.state_not_finite"
    assert [w["accepted_steps"] for w in r["final_states"]] == [2, 1]


@pytest.mark.parametrize(
    ("name", "changes", "field"),
    [
        ("reference-motion", {"dt": float("nan")}, "dt"),
        ("reference-motion", {"dt": 0}, "dt"),
        ("reference-motion", {"steps": True}, "steps"),
        ("reference-motion", {"worlds": 0}, "worlds"),
        ("reference-motion", {"selection": [1, 1]}, "selection"),
        ("reference-motion", {"selection": [2]}, "selection"),
        ("reference-motion", {"worlds": [{"initial_positions": [[1, 0]]}]}, "initial_positions"),
        ("reference-motion", {"workers": 2}, "workers"),
        ("reference-motion", {"future": 1}, "future"),
        ("rigid-free-fall", {"scheduler": "static"}, "scheduler"),
        ("rigid-free-fall", {"worlds": 2}, "worlds"),
        ("rigid-free-fall", {"solver": {"armijo": -1}}, "solver"),
        ("rigid-free-fall", {"config_version": 2}, "config_version"),
    ],
)
def test_config_errors(tmp_path, name: str, changes: dict[str, Any], field: str):
    source = tmp_path / "config.json"
    source.write_text(json.dumps(dict({"experiment": name, "config_version": 1}, **changes)))
    assert field in cli("run", "--config", source, "--output", tmp_path / "out", expected=2).stderr


def test_output_failure_and_conflicting_inputs(tmp_path):
    out = tmp_path / "out.json"
    cli("run", "reference-motion", "--output", out)
    cli("run", "reference-motion", "--config", out, "--output", out, expected=2)
    assert "worlds" in cli("run", "--config", out, "--worlds", "3", "--output", out, expected=2).stderr
    cli("run", "--config", out, "--output", tmp_path, expected=1)
    assert len(list(tmp_path.iterdir())) == 1


def test_call_failure_preserves_last_readable_boundary(tmp_path, monkeypatch):
    advance = Scene.advance_all
    read_state = Scene.read_state
    fail_readback = False

    def step(scene, request):
        nonlocal fail_readback
        if read_state(scene, 0).accepted_steps:
            fail_readback = True
            raise RuntimeError("step failed")
        return advance(scene, request)

    def read(scene, world):
        if fail_readback:
            raise RuntimeError("readback failed")
        return read_state(scene, world)

    monkeypatch.setattr(Scene, "advance_all", step)
    monkeypatch.setattr(Scene, "read_state", read)
    config = normalize(REGISTRY["reference-motion"].defaults(), {}, {"steps": 3})
    report = run(config, tmp_path / "failure.json")
    assert report["error"] == {"stage": "advance", "category": "RuntimeError", "message": "step failed"}
    assert report["readback_error"]["message"] == "readback failed"
    assert report["final_states"] == report["attempts"][0]["states"]
    assert [v["accepted_steps"] for v in report["final_states"]] == [1, 1]


@pytest.mark.parametrize("acceleration", [0.0, 1e-300])
def test_large_step_fall_reference(tmp_path, acceleration):
    source, out = tmp_path / "config.json", tmp_path / "fall.json"
    source.write_text(
        json.dumps(
            dict(
                config_version=1,
                experiment="rigid-free-fall",
                dt=1e155,
                steps=1,
                loads={"gravity": [acceleration, 0, 0]},
            )
        )
    )
    cli("run", "--config", source, "--output", out)
    r = read(out)
    assert r["summary"]["passed"] and r["attempts"][0]["results"][0]["status"] == "Converged"
    assert r["final_states"][0]["position"][0] == pytest.approx((acceleration * 1e155) * 1e155)


def test_unrepresentable_fall_reference(tmp_path):
    # Each native displacement rounds away at this initial position. Their exact sum eventually overflows.
    source, out = tmp_path / "config.json", tmp_path / "fall.json"
    source.write_text(
        json.dumps(
            dict(
                config_version=1,
                experiment="rigid-free-fall",
                dt=1,
                steps=3,
                loads={"gravity": [0, 0, 0]},
                initial_state={"position": [sys.float_info.max, 0, 0], "linear_velocity": [2.0**969, 0, 0]},
            )
        )
    )
    cli("run", "--config", source, "--output", out, expected=1)
    r = read(out)
    assert r["summary"]["stop_reason"] == "reference_out_of_range"
    assert r["reference_error"]["axis"] == 0 and r["summary"]["max_absolute_error"] is None
    assert r["attempts"][-1]["results"][0]["status"] == "Converged"


def test_native_identity_on_create_failure(tmp_path):
    source, out = tmp_path / "config.json", tmp_path / "fall.json"
    source.write_text(json.dumps(dict(config_version=1, experiment="rigid-free-fall", properties={"inertia": [0] * 9})))
    cli("run", "--config", source, "--output", out, expected=2)
    r = read(out)
    assert r["error"]["stage"] == "initialize" and "rigid_create" in r["error"]["message"]
    native = r["environment"]["native"]
    assert native["version"] and native["sha256"] == hashlib.sha256(Path(native["library"]).read_bytes()).hexdigest()


def test_channel_encoding_and_native_rejection(tmp_path):
    source, out = tmp_path / "config.json", tmp_path / "reference.json"
    event = dict(attempt=0, world=0, value=1, channel="\ud800")
    config = dict(config_version=1, experiment="reference-motion", inputs=[event])
    source.write_text(json.dumps(config), encoding="utf-8")
    assert "inputs[0].channel" in cli("run", "--config", source, "--output", out, expected=2).stderr
    assert not out.exists()
    event["channel"] = "未知"
    source.write_text(json.dumps(config), encoding="utf-8")
    cli("run", "--config", source, "--output", out, expected=1)
    diagnostic = read(out)["attempts"][0]["inputs"][0]["result"]["diagnostic"]
    assert diagnostic["source"] == "未知" and diagnostic["code"] == "input.disabled"


@pytest.mark.parametrize("revision", [True, 1.0])
@pytest.mark.parametrize("field", ["asset", "experiment"])
def test_nested_revisions_require_integer(tmp_path, field, revision):
    source, out = tmp_path / "config.json", tmp_path / "reference.json"
    config = dict(config_version=1, experiment="reference-motion")
    if field == "asset":
        obj = dict(config, asset={"generator": "reference-motion", "revision": revision})
    else:
        obj = dict(schema_version=1, experiment={"id": "reference-motion", "revision": revision}, config=config)
    source.write_text(json.dumps(obj))
    assert f"{field}.revision" in cli("run", "--config", source, "--output", out, expected=2).stderr
    assert not out.exists()
