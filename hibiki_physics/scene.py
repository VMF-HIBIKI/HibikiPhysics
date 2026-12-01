"""Reference-point scenes, World boundaries and one-shot scalar inputs."""

from __future__ import annotations

import ctypes as C
from collections.abc import Sequence
from dataclasses import dataclass

from . import _ffi as F

type Vector = tuple[float, float, float]
ZERO: Vector = (0.0, 0.0, 0.0)
MOTION_SCALE = "hibiki.reference_motion_scale"
SCHEDULERS = ("sequential", "static", "work-stealing")


@dataclass(frozen=True)
class WorldConfig:
    initial_positions: tuple[Vector, ...] = (ZERO,)
    velocity_scale: float = 1.0


@dataclass(frozen=True)
class SceneConfig:
    reference_velocities: tuple[Vector, ...] = ((1.0, 0.0, 0.0),)
    worlds: tuple[WorldConfig, ...] = (WorldConfig(),)
    enabled_inputs: tuple[str, ...] = ()
    scheduler: str = "sequential"
    workers: int | None = None


@dataclass(frozen=True)
class StepBy:
    duration: float


@dataclass(frozen=True)
class AdvanceTo:
    time: float


@dataclass(frozen=True)
class Diagnostic:
    world: int
    boundary_time: float
    accepted_steps: int
    source: str
    code: str
    message: str


@dataclass(frozen=True)
class InputResult:
    diagnostic: Diagnostic | None


@dataclass(frozen=True)
class AdvanceReport:
    world: int
    request: StepBy | AdvanceTo
    committed_time: float
    accepted_steps: int
    status: str
    reason: str
    diagnostic: Diagnostic | None


@dataclass(frozen=True)
class WorldState:
    positions: tuple[Vector, ...]
    committed_time: float
    accepted_steps: int


@dataclass(frozen=True)
class Selection:
    slot: str
    implementation: str


def _points(values: tuple[Vector, ...]):
    return (F.Vec3 * len(values))(*(F.array(F.Vec3, v) for v in values))


def _diagnostic(value: F.Report | F.Input) -> Diagnostic | None:
    if not value.has_error:
        return None
    e = value.error
    return Diagnostic(
        e.world, e.boundary_time, e.accepted_steps, F.string(e.source), F.string(e.code), F.string(e.message)
    )


def _request(value: StepBy | AdvanceTo):
    if isinstance(value, StepBy):
        return F.Request(kind=0, value=value.duration)
    if isinstance(value, AdvanceTo):
        return F.Request(kind=1, value=value.time)
    raise ValueError("expected StepBy or AdvanceTo")


class Scene(F.Owner):
    def __init__(self, config: SceneConfig):
        models = _points(config.reference_velocities)
        worlds = (F.World * len(config.worlds))(
            *(
                F.World(
                    positions=_points(w.initial_positions),
                    count=len(w.initial_positions),
                    velocity_scale=w.velocity_scale,
                )
                for w in config.worlds
            )
        )
        inputs = (F.Text * len(config.enabled_inputs))(*(F.encoded(v) for v in config.enabled_inputs))
        workers = config.workers if config.workers is not None else (1 if config.scheduler == "sequential" else 2)
        native = F.Config(
            velocities=models,
            point_count=len(models),
            worlds=worlds,
            world_count=len(worlds),
            inputs=inputs,
            input_count=len(inputs),
            scheduler=SCHEDULERS.index(config.scheduler),
            workers=F.count(workers),
        )
        super().__init__("scene", "scene_compile", C.byref(native))

    @property
    def world_count(self) -> int:
        with self._lock:
            out = F.U64()
            self._lib.call("scene_world_count", self._require_open(), C.byref(out))
            return out.value

    @property
    def selections(self) -> tuple[Selection, ...]:
        with self._result("scene_selections") as r:
            selections = (self._at(r, "selection", i, F.Selection) for i in range(self._count(r)))
            return tuple(Selection(F.string(s.slot), F.string(s.implementation)) for s in selections)

    def read_state(self, world: int) -> WorldState:
        with self._result("scene_read_state", F.index(world)) as r:
            state = self._at(r, "state", 0, F.State)
            points = (self._at(r, "position", i, F.Vec3) for i in range(state.point_count))
            return WorldState(tuple((p[0], p[1], p[2]) for p in points), state.time, state.accepted_steps)

    def _reports(self, r: F.Handle) -> tuple[AdvanceReport, ...]:
        reports = []
        for i in range(self._count(r)):
            v = self._at(r, "report", i, F.Report)
            request = StepBy(v.request.value) if v.request.kind == 0 else AdvanceTo(v.request.value)
            reports.append(
                AdvanceReport(
                    v.world,
                    request,
                    v.committed_time,
                    v.accepted_steps,
                    ("Accepted", "AlreadyAtTarget", "Rejected")[v.status],
                    ("None", "TargetInPast", "TimeOverflow", "TimeNotAdvanced", "StateNotFinite", "StepCountOverflow")[
                        v.reason
                    ],
                    _diagnostic(v),
                )
            )
        return tuple(reports)

    def advance(self, world: int, request: StepBy | AdvanceTo) -> AdvanceReport:
        with self._result("scene_advance", F.index(world), C.byref(_request(request))) as r:
            return self._reports(r)[0]

    def advance_all(self, request: StepBy | AdvanceTo) -> tuple[AdvanceReport, ...]:
        with self._result("scene_advance_all", C.byref(_request(request))) as r:
            return self._reports(r)

    def advance_batch(self, selection: Sequence[int], request: StepBy | AdvanceTo) -> tuple[AdvanceReport, ...]:
        worlds = (F.U64 * len(selection))(*(F.index(i) for i in selection))
        with self._result("scene_advance_batch", worlds, len(worlds), C.byref(_request(request))) as r:
            return self._reports(r)

    def submit_input(self, world: int, channel: str, value: float) -> InputResult:
        with self._result("scene_submit_input", F.index(world), C.byref(F.encoded(channel)), value) as r:
            return InputResult(_diagnostic(self._at(r, "input", 0, F.Input)))


def compile_scene(config: SceneConfig = SceneConfig()) -> Scene:
    return Scene(config)
