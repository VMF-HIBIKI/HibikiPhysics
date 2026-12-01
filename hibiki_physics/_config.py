"""Normalize the v1 replay configuration before starting an experiment."""

from __future__ import annotations

import copy
import math
from dataclasses import asdict
from typing import Any

from .rigid import Kinematics, RigidBodyProperties, RigidNewtonConfig, RigidStepLoads
from .scene import MOTION_SCALE, SCHEDULERS

type Config = dict[str, Any]


def integer(value: Any, path: str, minimum: int = 0) -> int:
    if type(value) is not int or not minimum <= value < 2**64:
        raise ValueError(f"{path}: expected uint64 >= {minimum}")
    return value


def number(value: Any, path: str) -> float:
    if type(value) not in (int, float):
        raise ValueError(f"{path}: expected a finite number")
    try:
        if math.isfinite(value):
            return float(value)
    except OverflowError:
        pass
    raise ValueError(f"{path}: expected a finite number")


def keys(obj: Any, allowed: set[str], path: str) -> Config:
    if not isinstance(obj, dict):
        raise ValueError(f"{path}: expected an object")
    if unknown := obj.keys() - allowed:
        raise ValueError(f"{path}: unknown field {sorted(unknown)[0]}")
    return obj


def check_identity(value: Any, expected: Config, path: str) -> None:
    obj = keys(value, set(expected), path)
    for field, target in expected.items():
        if field not in obj or type(obj[field]) is not type(target) or obj[field] != target:
            raise ValueError(f"{path}.{field}: expected {target!r}")


def sequence(value: Any, path: str) -> list[Any]:
    if not isinstance(value, (list, tuple)):
        raise ValueError(f"{path}: expected an array")
    return list(value)


def vector(value: Any, length: int, path: str) -> tuple[float, ...]:
    parts = sequence(value, path)
    if len(parts) != length:
        raise ValueError(f"{path}: expected {length} components")
    return tuple(number(v, f"{path}[{i}]") for i, v in enumerate(parts))


def worlds(n: int) -> list[Config]:
    return [
        {"initial_positions": [(float(i), 0.0, 0.0)], "velocity_scale": float(i + 1), "original_world": i}
        for i in range(n)
    ]


def defaults(name: str) -> Config:
    common: Config = dict(
        experiment=name,
        config_version=1,
        experiment_revision=1,
        dt=0.01,
        steps=8,
        abs_tol=1e-12,
        rel_tol=1e-12,
        units="SI",
        precision="float64",
        randomization="none",
        asset={"generator": name, "revision": 1},
        stop_policy="first_failed_attempt",
        step_policy="fixed-duration",
    )
    if name == "reference-motion":
        return dict(
            common,
            reference_velocities=[(1.0, 0.0, 0.0)],
            worlds=worlds(2),
            scheduler="sequential",
            workers=1,
            enabled_inputs=[MOTION_SCALE],
            inputs=[dict(attempt=0, world=0, channel=MOTION_SCALE, value=2.0)],
            selection=None,
            coordinates="world XYZ",
        )
    if name == "rigid-free-fall":
        return dict(
            common,
            properties=asdict(RigidBodyProperties()),
            initial_state=asdict(Kinematics()),
            loads=asdict(RigidStepLoads(gravity=(0.0, 0.0, -9.81))),
            solver=asdict(RigidNewtonConfig(record_trace=True)),
            coordinates="world COM, XYZW, row-major body inertia",
        )
    raise ValueError(f"experiment: unknown id {name!r}")


def _record(value: Any, template: Config, path: str) -> Config:
    values = keys(value, set(template), path)
    out = {}
    for k, default in template.items():
        v = values.get(k, default)
        label = f"{path}.{k}"
        if isinstance(default, tuple):
            out[k] = vector(v, len(default), label)
        elif type(default) is bool:
            if type(v) is not bool:
                raise ValueError(f"{label}: expected boolean")
            out[k] = v
        elif type(default) is int:
            out[k] = integer(v, label)
        else:
            out[k] = number(v, label)
    return out


def _reference(c: Config) -> None:
    c["reference_velocities"] = [
        vector(v, 3, f"reference_velocities[{i}]")
        for i, v in enumerate(sequence(c["reference_velocities"], "reference_velocities"))
    ]
    if not c["reference_velocities"]:
        raise ValueError("reference_velocities: expected at least one point")
    entries = sequence(c["worlds"], "worlds")
    if not entries:
        raise ValueError("worlds: expected at least one World")
    c["worlds"] = []
    for i, entry in enumerate(entries):
        path = f"worlds[{i}]"
        w = keys(entry, {"initial_positions", "velocity_scale", "original_world"}, path)
        pos = sequence(w.get("initial_positions"), path + ".initial_positions")
        if len(pos) != len(c["reference_velocities"]):
            raise ValueError(f"{path}.initial_positions: must match reference_velocities")
        c["worlds"].append(
            dict(
                initial_positions=[vector(p, 3, path + ".initial_positions") for p in pos],
                velocity_scale=number(w.get("velocity_scale", 1), path + ".velocity_scale"),
                original_world=integer(w.get("original_world", i), path + ".original_world"),
            )
        )
    if c["scheduler"] not in SCHEDULERS:
        raise ValueError("scheduler: unknown implementation")
    integer(c["workers"], "workers", 1)
    if c["scheduler"] == "sequential" and c["workers"] != 1:
        raise ValueError("workers: sequential requires 1")

    def world_index(v: Any, path: str) -> int:
        i = integer(v, path)
        if i >= len(entries):
            raise ValueError(f"{path}: World out of range")
        return i

    if c["selection"] is not None:
        selected = [world_index(v, "selection") for v in sequence(c["selection"], "selection")]
        if len(set(selected)) != len(selected):
            raise ValueError("selection: duplicate World")
        c["selection"] = selected
    enabled = sequence(c["enabled_inputs"], "enabled_inputs")
    if any(v != MOTION_SCALE for v in enabled) or len(enabled) > 1:
        raise ValueError("enabled_inputs: unknown or duplicate input")
    c["enabled_inputs"] = enabled
    inputs = []
    for i, item in enumerate(sequence(c["inputs"], "inputs")):
        path = f"inputs[{i}]"
        item = keys(item, {"world", "attempt", "channel", "value"}, path)
        attempt = integer(item.get("attempt"), path + ".attempt")
        channel = item.get("channel")
        if attempt >= c["steps"]:
            raise ValueError(f"{path}.attempt: expected attempt within steps")
        if not isinstance(channel, str):
            raise ValueError(f"{path}.channel: expected a string")
        try:
            channel.encode("utf-8")
        except UnicodeEncodeError as exc:
            raise ValueError(f"{path}.channel: expected a UTF-8 encodable string") from exc
        inputs.append(
            dict(
                attempt=attempt,
                world=world_index(item.get("world"), path + ".world"),
                channel=channel,
                value=number(item.get("value"), path + ".value"),
            )
        )
    c["inputs"] = inputs


def normalize(base: Config, supplied: Config, overrides: Config) -> Config:
    keys(supplied, set(base), "config")
    keys(overrides, set(base), "options")
    c = base | copy.deepcopy(supplied) | overrides
    for k in (
        "experiment",
        "config_version",
        "experiment_revision",
        "units",
        "precision",
        "randomization",
        "stop_policy",
        "step_policy",
        "coordinates",
    ):
        if c[k] != base[k] or type(c[k]) is not type(base[k]):
            raise ValueError(f"config.{k}: unsupported value")
    check_identity(c["asset"], base["asset"], "config.asset")
    integer(c["steps"], "steps", 1)
    for k in ("dt", "rel_tol", "abs_tol"):
        c[k] = number(c[k], k)
        if c[k] < 0 or (k == "dt" and c[k] == 0):
            raise ValueError(f"{k}: outside allowed range")
    if c["experiment"] == "reference-motion":
        if "worlds" in overrides:
            n = integer(overrides["worlds"], "worlds", 1)
            if isinstance(supplied.get("worlds"), list) and len(supplied["worlds"]) != n:
                raise ValueError("worlds: count conflicts with explicit config.worlds")
            c["worlds"] = supplied["worlds"] if isinstance(supplied.get("worlds"), list) else n
        if type(c["worlds"]) is int:
            c["worlds"] = worlds(integer(c["worlds"], "worlds", 1))
        if "workers" not in supplied and "workers" not in overrides:
            c["workers"] = 1 if c["scheduler"] == "sequential" else 2
        _reference(c)
    else:
        for k in ("properties", "initial_state", "loads", "solver"):
            c[k] = _record(c[k], base[k], k)
        if c["properties"]["mass"] <= 0:
            raise ValueError("properties.mass: must be positive")
        if any(c["initial_state"]["angular_velocity_world"]) or any(c["loads"]["torque"]):
            raise ValueError("initial_state.angular_velocity_world and loads.torque must be zero for free fall")
        s = c["solver"]
        if not (
            s["gradient_tolerance"] > 0
            and 0 < s["armijo"] < 0.5
            and 0 < s["shrink"] < 1
            and 0 < s["min_alpha"] <= 1
            and s["initial_relative_damping"] > 0
            and s["damping_growth"] > 1
        ):
            raise ValueError("solver: invalid Newton parameters")
    return c


def extract_world(config: Config, world: int) -> Config:
    c = copy.deepcopy(config)
    if c["experiment"] != "reference-motion" or not 0 <= world < len(c["worlds"]):
        raise ValueError("extract-world: expected a reference-motion World index")
    c["worlds"] = [c["worlds"][world]]
    c["selection"] = None if c["selection"] is None or world in c["selection"] else []
    c["inputs"] = [dict(entry, world=0) for entry in c["inputs"] if entry["world"] == world]
    c["scheduler"], c["workers"] = "sequential", 1
    return c
