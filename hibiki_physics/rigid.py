"""Single free rigid body in SI units, with world COM poses and XYZW rotations."""

from __future__ import annotations

import ctypes as C
from dataclasses import asdict, dataclass

from . import _ffi as F
from .scene import ZERO, Vector


@dataclass(frozen=True)
class RigidBodyProperties:
    mass: float = 1.0
    local_com: Vector = ZERO
    inertia: tuple[float, ...] = (1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0)


@dataclass(frozen=True)
class Kinematics:
    position: Vector = ZERO
    orientation: tuple[float, float, float, float] = (0.0, 0.0, 0.0, 1.0)
    linear_velocity: Vector = ZERO
    angular_velocity_world: Vector = ZERO


@dataclass(frozen=True)
class RigidState(Kinematics):
    angular_velocity_body: Vector = ZERO


@dataclass(frozen=True)
class RigidStepLoads:
    gravity: Vector = ZERO
    force: Vector = ZERO
    torque: Vector = ZERO


@dataclass(frozen=True)
class RigidNewtonConfig:
    gradient_tolerance: float = 1e-10
    max_iterations: int = 32
    armijo: float = 1e-4
    shrink: float = 0.5
    max_backtracks: int = 24
    min_alpha: float = 2**-24
    initial_relative_damping: float = 1e-6
    damping_growth: float = 10.0
    max_damping_retries: int = 12
    record_trace: bool = False


@dataclass(frozen=True)
class Iteration:
    energy_before: float
    energy_after: float
    energy_change: float
    slope: float
    alpha: float
    gradient_infinity_norm: float
    relative_damping: float
    backtracks: int


@dataclass(frozen=True)
class RigidStepDiagnostics:
    status: str
    failure_stage: str | None
    step_size: float
    iterations: int
    evaluation_count: int
    damping_retries: int
    backtracks: int
    non_finite_trials: int
    initial_energy: float | None
    final_energy: float | None
    initial_gradient_infinity_norm: float | None
    final_gradient_infinity_norm: float | None
    final_translation_residual: float | None
    final_rotation_residual: float | None
    last_translation_increment_norm: float | None
    last_rotation_increment_norm: float | None
    last_alpha: float | None
    last_slope: float | None
    last_relative_damping: float | None
    max_relative_damping: float | None
    direction_linear_residual: float | None
    last_valid_proposal: str | None
    last_invalid_proposal: str | None
    trace: tuple[Iteration, ...]


_STATUS = [
    "Converged",
    "IterationLimit",
    "Stagnation",
    "LineSearchFailed",
    "FactorizationFailed",
    "NonMinimumStationary",
    "RotationIncrementLimit",
    "NumericalFailure",
]
_STAGES = (None, "Prepare", "Evaluate", "Direction", "Search", "Reconstruct")
_PROPOSALS = (None, "Accepted", "Unchanged", "NonFinite", "RotationIncrementLimit", "ArmijoRejected")
_OPTIONALS = (
    "initial_energy",
    "final_energy",
    "initial_gradient_infinity_norm",
    "final_gradient_infinity_norm",
    "final_translation_residual",
    "final_rotation_residual",
    "last_translation_increment_norm",
    "last_rotation_increment_norm",
    "last_alpha",
    "last_slope",
    "last_relative_damping",
    "max_relative_damping",
    "direction_linear_residual",
)


class RigidBody(F.Owner):
    def __init__(
        self, properties: RigidBodyProperties = RigidBodyProperties(), initial_state: Kinematics = Kinematics()
    ):
        p = F.Properties(
            mass=properties.mass,
            local_com=F.array(F.Vec3, properties.local_com),
            inertia=F.array(F.Matrix, properties.inertia),
        )
        s = F.Kinematics(
            position=F.array(F.Vec3, initial_state.position),
            orientation=F.array(F.Quat, initial_state.orientation),
            linear_velocity=F.array(F.Vec3, initial_state.linear_velocity),
            angular_velocity_world=F.array(F.Vec3, initial_state.angular_velocity_world),
        )
        super().__init__("rigid", "rigid_create", C.byref(p), C.byref(s))

    def read_state(self) -> RigidState:
        with self._result("rigid_read_state") as r:
            state = self._at(r, "rigid_state", 0, F.RigidState)
            k = state.kinematics
            return RigidState(
                tuple(k.position),
                tuple(k.orientation),
                tuple(k.linear_velocity),
                tuple(k.angular_velocity_world),
                tuple(state.angular_velocity_body),
            )

    def step(
        self, dt: float, loads: RigidStepLoads = RigidStepLoads(), solver: RigidNewtonConfig = RigidNewtonConfig()
    ) -> RigidStepDiagnostics:
        forces = F.Loads(**{k: F.array(F.Vec3, v) for k, v in asdict(loads).items()})
        params = asdict(solver)
        for key in ("max_iterations", "max_backtracks", "max_damping_retries"):
            F.count(params[key])
        if type(solver.record_trace) is not bool:
            raise ValueError("record_trace must be boolean")
        with self._result("rigid_step", dt, C.byref(forces), C.byref(F.Solver(**params))) as r:
            d = self._at(r, "diagnostics", 0, F.RigidDiagnostics)
            trace = []
            for i in range(d.trace_count):
                item = self._at(r, "iteration", i, F.Iteration)
                trace.append(Iteration(**{k: getattr(item, k) for k in Iteration.__dataclass_fields__}))
            values = {k: getattr(d, k) if d.present & (1 << i) else None for i, k in enumerate(_OPTIONALS)}
            return RigidStepDiagnostics(
                status=_STATUS[d.status],
                failure_stage=_STAGES[d.failure_stage],
                step_size=d.step_size,
                iterations=d.iterations,
                evaluation_count=d.evaluation_count,
                damping_retries=d.damping_retries,
                backtracks=d.backtracks,
                non_finite_trials=d.non_finite_trials,
                last_valid_proposal=_PROPOSALS[d.last_valid_proposal],
                last_invalid_proposal=_PROPOSALS[d.last_invalid_proposal],
                trace=tuple(trace),
                **values,
            )
