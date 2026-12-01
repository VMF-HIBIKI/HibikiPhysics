"""Headless experiments and v1 JSON archives."""

from __future__ import annotations

import hashlib
import json
import math
import os
import platform
import subprocess
import sys
import tempfile
import time
import tomllib
from dataclasses import asdict, dataclass
from fractions import Fraction
from pathlib import Path
from typing import Any, Callable

from ._config import Config, defaults
from ._ffi import ROOT, load
from .rigid import Kinematics, RigidBody, RigidBodyProperties, RigidNewtonConfig, RigidStepLoads
from .scene import SceneConfig, StepBy, WorldConfig, compile_scene

type Report = dict[str, Any]


def _environment() -> Report:
    def git(*args: str) -> str:
        try:
            return subprocess.check_output(["git", *args], cwd=ROOT, stderr=subprocess.DEVNULL, text=True).strip()
        except (OSError, subprocess.SubprocessError):
            return "unknown"

    digest = hashlib.sha256()
    for path in sorted(Path(__file__).parent.glob("*.py")):
        digest.update(path.name.encode() + b"\0" + hashlib.sha256(path.read_bytes()).digest())
    cpu = platform.processor()
    with (ROOT / "pyproject.toml").open("rb") as stream:
        project = tomllib.load(stream)["project"]
    return dict(
        platform=platform.platform(),
        architecture=platform.machine(),
        cpu=cpu or None,
        cpu_count=os.cpu_count(),
        cpu_identity_note=None if cpu else "platform.processor returned empty",
        cpu_count_note=None if os.cpu_count() else "os.cpu_count unavailable",
        python=sys.version,
        backend="CPU",
        package=dict(
            project=project["name"],
            version=project["version"],
            source=str(ROOT),
            revision=git("rev-parse", "HEAD"),
            changes=git("status", "--porcelain", "--", "hibiki_physics"),
            sha256=digest.hexdigest(),
        ),
        locks={
            p: hashlib.sha256((ROOT / p).read_bytes()).hexdigest()
            for p in ("uv.lock", "tools/toolchain-lock.json")
            if (ROOT / p).is_file()
        },
    )


def _attempt(report: Report, n: int) -> Report:
    a: Report = dict(
        attempt=n, inputs=[], results=[], states=[], request={"kind": "StepBy", "value": report["config"]["dt"]}
    )
    report["attempts"].append(a)
    return a


def _final_states(report: Report, read: Callable[[], list[Report]]) -> None:
    # A step may have committed before Python finished copying its result.
    # Try a fresh read, preserving the original call error if readback also fails.
    original_error = sys.exception()
    try:
        report["final_states"] = read()
    except Exception as exc:
        if original_error is None:
            raise
        report["readback_error"] = dict(category=type(exc).__name__, message=str(exc))
        report["final_states"] = next(
            (a["states"] for a in reversed(report["attempts"]) if a["states"]), report["initial_states"]
        )


def _measure(report: Report, actual: float, expected: float) -> None:
    s, c = report["summary"], report["config"]
    error = abs(actual - expected)
    s["max_absolute_error"] = max(s["max_absolute_error"], error)
    if not math.isfinite(expected) or not math.isclose(actual, expected, rel_tol=c["rel_tol"], abs_tol=c["abs_tol"]):
        if s["stop_reason"] == "completed":
            s["stop_reason"] = "tolerance_exceeded"


def _reference(c: Config, r: Report) -> None:
    config = SceneConfig(
        tuple(c["reference_velocities"]),
        tuple(WorldConfig(tuple(w["initial_positions"]), w["velocity_scale"]) for w in c["worlds"]),
        tuple(c["enabled_inputs"]),
        c["scheduler"],
        c["workers"],
    )
    s = r["summary"]
    with compile_scene(config) as scene:
        r["composition"] = dict(
            selections=[asdict(v) for v in scene.selections],
            scheduler=c["scheduler"],
            requested_workers=c["workers"],
            mode="all" if c["selection"] is None else "batch",
            engine_version=r["environment"]["native"]["version"],
        )

        def states() -> list[Report]:
            return [dict(world=i, **asdict(scene.read_state(i))) for i in range(scene.world_count)]

        r["initial_states"] = states()
        expected = [[list(p) for p in w.initial_positions] for w in config.worlds]
        accepted = [0] * scene.world_count
        pending: dict[int, float] = {}
        selected = list(range(scene.world_count)) if c["selection"] is None else c["selection"]
        try:
            for n in range(c["steps"]):
                a = _attempt(r, n)
                r["stage"] = "submit_input"
                for event in c["inputs"]:
                    if event["attempt"] != n:
                        continue
                    receipt = scene.submit_input(event["world"], event["channel"], event["value"])
                    a["inputs"].append(dict(event, result=asdict(receipt)))
                    if receipt.diagnostic:
                        s["stop_reason"] = "input_rejected"
                    else:
                        pending[event["world"]] = event["value"]
                r["stage"] = "advance"
                request = StepBy(c["dt"])
                reports = (
                    scene.advance_all(request) if c["selection"] is None else scene.advance_batch(selected, request)
                )
                for v in reports:
                    echo = v.request
                    request_value = echo.duration if isinstance(echo, StepBy) else echo.time
                    a["results"].append(dict(asdict(v), request={"kind": type(echo).__name__, "value": request_value}))
                if [v.world for v in reports] != selected:
                    s["stop_reason"] = "selection_mismatch"
                for v in reports:
                    s["attempted"] += 1
                    if v.status == "Accepted":
                        s["accepted"] += 1
                        accepted[v.world] += 1
                        scale = pending.pop(v.world, 1.0)
                        for p, velocity in zip(expected[v.world], config.reference_velocities, strict=True):
                            for axis in range(3):
                                p[axis] += velocity[axis] * config.worlds[v.world].velocity_scale * scale * c["dt"]
                    elif v.status == "AlreadyAtTarget":
                        s["no_op"] += 1
                    else:
                        s["rejected"] += 1
                        s["stop_reason"] = "world_rejected"
                r["stage"] = "read_state"
                a["states"] = states()
                for i, state in enumerate(a["states"]):
                    _measure(r, state["committed_time"], accepted[i] * c["dt"])
                    if state["accepted_steps"] != accepted[i]:
                        s["stop_reason"] = "step_count_mismatch"
                    for pos, ref in zip(state["positions"], expected[i], strict=True):
                        for actual, target in zip(pos, ref, strict=True):
                            _measure(r, actual, target)
                if s["stop_reason"] != "completed":
                    break
        finally:
            _final_states(r, states)
            s["completed_time"] = [v["committed_time"] for v in r["final_states"]]


def _fall(c: Config, r: Report) -> None:
    p = RigidBodyProperties(**c["properties"])
    initial = Kinematics(**c["initial_state"])
    loads = RigidStepLoads(**c["loads"])
    solver = RigidNewtonConfig(**c["solver"])
    s = r["summary"]
    with RigidBody(p, initial) as body:
        r["composition"] = dict(
            solver="SolveFreeRigidStep", mode="single", engine_version=r["environment"]["native"]["version"]
        )
        r["initial_states"] = [asdict(body.read_state())]
        # Evaluate the discrete oracle exactly for the supplied binary floats.
        # A squared timestep can overflow before multiplication by a small acceleration.
        h = Fraction(c["dt"])
        delta_v = [
            h * (Fraction(g) + Fraction(f) / Fraction(p.mass)) for g, f in zip(loads.gravity, loads.force, strict=True)
        ]
        try:
            for n in range(1, c["steps"] + 1):
                a = _attempt(r, n - 1)
                r["stage"] = "rigid_step"
                d = body.step(c["dt"], loads, solver)
                a["results"].append(asdict(d))
                s["attempted"] += 1
                r["stage"] = "read_state"
                state = body.read_state()
                a["states"].append(asdict(state))
                if d.status != "Converged":
                    s["rejected"] += 1
                    s["stop_reason"] = "solver_failed"
                    break
                s["accepted"] += 1
                for axis in range(3):
                    v0 = Fraction(initial.linear_velocity[axis])
                    x0 = Fraction(initial.position[axis])
                    try:
                        velocity = float(v0 + n * delta_v[axis])
                        position = float(x0 + n * h * (v0 + (n + 1) * delta_v[axis] / 2))
                    except OverflowError:
                        r["reference_error"] = dict(
                            attempt=n - 1, axis=axis, message="Discrete reference exceeds float64 range"
                        )
                        s["stop_reason"] = "reference_out_of_range"
                        s["max_absolute_error"] = None
                        return
                    _measure(r, state.linear_velocity[axis], velocity)
                    _measure(r, state.position[axis], position)
                if s["stop_reason"] != "completed":
                    break
        finally:
            _final_states(r, lambda: [asdict(body.read_state())])
            s["completed_time"] = [s["accepted"] * c["dt"]]


@dataclass(frozen=True)
class Experiment:
    revision: int
    defaults: Callable[[], Config]
    run: Callable[[Config, Report], None]
    property: str
    limitation: str


REGISTRY = {
    "reference-motion": Experiment(
        1,
        lambda: defaults("reference-motion"),
        _reference,
        "Per-component discrete position, accepted time and World isolation",
        "Fixed-duration reference-point motion",
    ),
    "rigid-free-fall": Experiment(
        1,
        lambda: defaults("rigid-free-fall"),
        _fall,
        "Discrete constant-acceleration velocity and position",
        "One free rigid body with zero torque and angular velocity",
    ),
}


def run(config: Config, output: Path) -> Report:
    name = config["experiment"]
    exp = REGISTRY[name]
    r: Report = dict(
        schema_version=1,
        experiment=dict(id=name, revision=exp.revision),
        config=config,
        environment=_environment(),
        composition={},
        initial_states=[],
        attempts=[],
        final_states=[],
        reproduction=dict(
            argv=[
                sys.executable,
                "-m",
                "hibiki_physics",
                "run",
                "--config",
                str(output),
                "--output",
                str(output.with_name(output.stem + "-repeat.json")),
            ],
            extract_world="Add --extract-world INDEX to replay a single reference World with remapped inputs.",
        ),
        stage="initialize",
        summary=dict(
            attempted=0,
            accepted=0,
            rejected=0,
            no_op=0,
            completed_time=[],
            stop_reason="completed",
            property=exp.property,
            limitation=exp.limitation,
            abs_tol=config["abs_tol"],
            rel_tol=config["rel_tol"],
            max_absolute_error=0.0,
            timing_scope="native initialization, attempts, state copies and property checks",
        ),
    )
    start = time.perf_counter()
    try:
        r["environment"]["native"] = load().build_info()
        exp.run(config, r)
    except (ValueError, RuntimeError, IndexError, OSError, ArithmeticError, MemoryError) as exc:
        r["error"] = dict(stage=r["stage"], category=type(exc).__name__, message=str(exc))
        r["summary"]["stop_reason"] = "call_failed"
    finally:
        r["summary"]["elapsed_seconds"] = time.perf_counter() - start
        del r["stage"]
    r["summary"]["passed"] = r["summary"]["stop_reason"] == "completed"
    return r


def _finite_json(value: Any) -> Any:
    if isinstance(value, dict):
        return {k: _finite_json(v) for k, v in value.items()}
    if isinstance(value, (tuple, list)):
        return [_finite_json(v) for v in value]
    if isinstance(value, float) and not math.isfinite(value):
        return "NaN" if math.isnan(value) else ("+Infinity" if value > 0 else "-Infinity")
    return value


def write_report(path: Path, report: Report) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = None
    try:
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=path.parent, delete=False) as stream:
            tmp = Path(stream.name)
            json.dump(_finite_json(report), stream, ensure_ascii=False, indent=2, allow_nan=False)
            stream.write("\n")
        os.replace(tmp, path)
    finally:
        if tmp is not None:
            tmp.unlink(missing_ok=True)
