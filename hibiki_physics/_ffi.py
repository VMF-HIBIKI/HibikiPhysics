"""ctypes definitions for the fixed x64 v1 C ABI."""

from __future__ import annotations

import ctypes as C
import hashlib
import os
import threading
from contextlib import contextmanager
from functools import cache
from pathlib import Path
from typing import Any, Iterator, Self

U64 = C.c_uint64
U32 = C.c_uint32
Handle = C.c_void_p
Vec3 = C.c_double * 3
Quat = C.c_double * 4
Matrix = C.c_double * 9
ROOT = Path(__file__).resolve().parent.parent


class Record(C.Structure):
    _fields_ = [("struct_size", U64)]

    def __init__(self, **values: Any):
        super().__init__(struct_size=C.sizeof(self), **values)


class Text(Record):
    _fields_ = [("data", C.c_void_p), ("length", U64)]


class World(Record):
    _fields_ = [("positions", C.POINTER(Vec3)), ("count", U64), ("velocity_scale", C.c_double)]


class Config(Record):
    _fields_ = [
        ("velocities", C.POINTER(Vec3)),
        ("point_count", U64),
        ("worlds", C.POINTER(World)),
        ("world_count", U64),
        ("inputs", C.POINTER(Text)),
        ("input_count", U64),
        ("scheduler", U32),
        ("workers", U64),
    ]


class Request(Record):
    _fields_ = [("kind", U32), ("value", C.c_double)]


class State(Record):
    _fields_ = [("time", C.c_double), ("accepted_steps", U64), ("point_count", U64)]


class Selection(Record):
    _fields_ = [("slot", Text), ("implementation", Text)]


class Diagnostic(Record):
    _fields_ = [
        ("world", U64),
        ("boundary_time", C.c_double),
        ("accepted_steps", U64),
        ("source", Text),
        ("code", Text),
        ("message", Text),
    ]


class Report(Record):
    _fields_ = [
        ("world", U64),
        ("request", Request),
        ("committed_time", C.c_double),
        ("accepted_steps", U64),
        ("status", U32),
        ("reason", U32),
        ("has_error", U32),
        ("error", Diagnostic),
    ]


class Input(Record):
    _fields_ = [("has_error", U32), ("error", Diagnostic)]


class Properties(Record):
    _fields_ = [("mass", C.c_double), ("local_com", Vec3), ("inertia", Matrix)]


class Kinematics(Record):
    _fields_ = [("position", Vec3), ("orientation", Quat), ("linear_velocity", Vec3), ("angular_velocity_world", Vec3)]


class RigidState(Record):
    _fields_ = [("kinematics", Kinematics), ("angular_velocity_body", Vec3)]


class Loads(Record):
    _fields_ = [("gravity", Vec3), ("force", Vec3), ("torque", Vec3)]


class Solver(Record):
    _fields_ = [
        ("gradient_tolerance", C.c_double),
        ("max_iterations", U64),
        ("armijo", C.c_double),
        ("shrink", C.c_double),
        ("max_backtracks", U64),
        ("min_alpha", C.c_double),
        ("initial_relative_damping", C.c_double),
        ("damping_growth", C.c_double),
        ("max_damping_retries", U64),
        ("record_trace", U32),
    ]


class Iteration(Record):
    _fields_ = [
        ("energy_before", C.c_double),
        ("energy_after", C.c_double),
        ("energy_change", C.c_double),
        ("slope", C.c_double),
        ("alpha", C.c_double),
        ("gradient_infinity_norm", C.c_double),
        ("relative_damping", C.c_double),
        ("backtracks", U64),
    ]


class RigidDiagnostics(Record):
    _fields_ = [
        ("status", U32),
        ("failure_stage", U32),
        ("step_size", C.c_double),
        ("iterations", U64),
        ("evaluation_count", U64),
        ("damping_retries", U64),
        ("backtracks", U64),
        ("non_finite_trials", U64),
        ("present", U32),
        ("initial_energy", C.c_double),
        ("final_energy", C.c_double),
        ("initial_gradient_infinity_norm", C.c_double),
        ("final_gradient_infinity_norm", C.c_double),
        ("final_translation_residual", C.c_double),
        ("final_rotation_residual", C.c_double),
        ("last_translation_increment_norm", C.c_double),
        ("last_rotation_increment_norm", C.c_double),
        ("last_alpha", C.c_double),
        ("last_slope", C.c_double),
        ("last_relative_damping", C.c_double),
        ("max_relative_damping", C.c_double),
        ("direction_linear_residual", C.c_double),
        ("last_valid_proposal", U32),
        ("last_invalid_proposal", U32),
        ("trace_count", U64),
    ]


class Build(Record):
    _fields_ = [
        ("version", Text),
        ("compiler", Text),
        ("build_type", Text),
        ("revision", Text),
        ("dirty", Text),
        ("assertions", U32),
        ("asan", U32),
    ]


SIGNATURES = {
    "build_info": [C.POINTER(Build)],
    "scene_compile": [C.POINTER(Config), C.POINTER(Handle)],
    "scene_destroy": [C.POINTER(Handle)],
    "scene_world_count": [Handle, C.POINTER(U64)],
    "scene_selections": [Handle, C.POINTER(Handle)],
    "scene_read_state": [Handle, U64, C.POINTER(Handle)],
    "scene_advance": [Handle, U64, C.POINTER(Request), C.POINTER(Handle)],
    "scene_advance_all": [Handle, C.POINTER(Request), C.POINTER(Handle)],
    "scene_advance_batch": [Handle, C.POINTER(U64), U64, C.POINTER(Request), C.POINTER(Handle)],
    "scene_submit_input": [Handle, U64, C.POINTER(Text), C.c_double, C.POINTER(Handle)],
    "rigid_create": [C.POINTER(Properties), C.POINTER(Kinematics), C.POINTER(Handle)],
    "rigid_destroy": [C.POINTER(Handle)],
    "rigid_read_state": [Handle, C.POINTER(Handle)],
    "rigid_step": [Handle, C.c_double, C.POINTER(Loads), C.POINTER(Solver), C.POINTER(Handle)],
    "result_count": [Handle, C.POINTER(U64)],
    "result_report_at": [Handle, U64, C.POINTER(Report)],
    "result_input_at": [Handle, U64, C.POINTER(Input)],
    "result_selection_at": [Handle, U64, C.POINTER(Selection)],
    "result_state_at": [Handle, U64, C.POINTER(State)],
    "result_position_at": [Handle, U64, C.POINTER(Vec3)],
    "result_rigid_state_at": [Handle, U64, C.POINTER(RigidState)],
    "result_diagnostics_at": [Handle, U64, C.POINTER(RigidDiagnostics)],
    "result_iteration_at": [Handle, U64, C.POINTER(Iteration)],
    "result_destroy": [C.POINTER(Handle)],
    "last_error": [C.POINTER(Text)],
}
LAYOUTS = [
    (Text, 24, "length", 16),
    (World, 32, "velocity_scale", 24),
    (Config, 72, "workers", 64),
    (Request, 24, "value", 16),
    (State, 32, "point_count", 24),
    (Selection, 56, "implementation", 32),
    (Diagnostic, 104, "message", 80),
    (Report, 176, "error", 72),
    (Input, 120, "error", 16),
    (Properties, 112, "inertia", 40),
    (Kinematics, 112, "angular_velocity_world", 88),
    (RigidState, 144, "angular_velocity_body", 120),
    (Loads, 80, "torque", 56),
    (Solver, 88, "record_trace", 80),
    (Iteration, 72, "backtracks", 64),
    (RigidDiagnostics, 192, "trace_count", 184),
    (Build, 136, "asan", 132),
]


def string(value: Text) -> str:
    return C.string_at(value.data, value.length).decode("utf-8")


def encoded(value: str) -> Text:
    data = value.encode("utf-8")
    return Text(data=C.cast(C.c_char_p(data), C.c_void_p), length=len(data))


def index(value: int) -> int:
    if type(value) is not int or not 0 <= value < 2**64:
        raise IndexError(f"index outside uint64 range: {value}")
    return value


def count(value: int) -> int:
    if type(value) is not int or not 0 <= value < 2**64:
        raise ValueError(f"count outside uint64 range: {value}")
    return value


def array(kind: Any, values: Any) -> Any:
    if len(values) != kind._length_:
        raise ValueError(f"expected {kind._length_} components, got {len(values)}")
    return kind(*values)


class Library:
    def __init__(self, path: Path):
        self.path = path
        try:
            if not path.is_absolute():
                raise ValueError("an absolute library path is required")
            if C.sizeof(Handle) != 8 or any(
                C.sizeof(t) != size or C.alignment(t) != 8 or getattr(t, field).offset != offset
                for t, size, field, offset in LAYOUTS
            ):
                raise ValueError("incompatible ctypes x64 layout")
            self.dll = C.CDLL(str(path))
            probe = self.dll.hibiki_v1_abi_version
            probe.argtypes = []
            probe.restype = U32
            self.version = probe()
            if self.version >> 16 != 1:
                raise ValueError(f"unsupported ABI 0x{self.version:08x}")
            for name, args in SIGNATURES.items():
                fn = getattr(self.dll, "hibiki_v1_" + name)
                fn.argtypes = args
                fn.restype = U32
            with path.open("rb") as stream:
                self.sha256 = hashlib.file_digest(stream, "sha256").hexdigest()
        except (AttributeError, OSError, ValueError) as exc:
            raise RuntimeError(f"cannot load {path} (requires Hibiki C ABI v1): {exc}") from exc

    def call(self, name: str, *args: Any) -> None:
        status = getattr(self.dll, "hibiki_v1_" + name)(*args)
        if status:
            message = Text()
            self.dll.hibiki_v1_last_error(C.byref(message))
            detail = C.string_at(message.data, message.length).decode("utf-8", errors="replace")
            error = {1: ValueError, 2: IndexError, 3: MemoryError}.get(status, RuntimeError)
            raise error(f"{name}: {detail}")

    def build_info(self) -> dict[str, Any]:
        out = Build()
        self.call("build_info", C.byref(out))
        return {
            **{key: string(getattr(out, key)) for key in ("version", "compiler", "build_type", "revision", "dirty")},
            "assertions": bool(out.assertions),
            "asan": bool(out.asan),
            "abi_version": self.version,
            "library": str(self.path),
            "sha256": self.sha256,
        }


@cache
def _library(path: Path) -> Library:
    return Library(path)


def load() -> Library:
    path = os.environ.get("HIBIKI_PHYSICS_LIBRARY")
    return _library(Path(path) if path is not None else ROOT / "install/windows-relwithdebinfo/bin/hibiki_capi.dll")


class Owner:
    def __init__(self, kind: str, create: str, *args: Any):
        self._lock = threading.RLock()
        self._lib = load()
        self._destroy = kind + "_destroy"
        self._handle = Handle()
        try:
            self._lib.call(create, *args, C.byref(self._handle))
        except BaseException:
            self.close()
            raise

    def _require_open(self) -> Handle:
        if not self._handle:
            raise RuntimeError("native handle is closed")
        return self._handle

    @contextmanager
    def _result(self, name: str, *args: Any) -> Iterator[Handle]:
        with self._lock:
            result = Handle()
            try:
                self._lib.call(name, self._require_open(), *args, C.byref(result))
                yield result
            finally:
                if result:
                    self._lib.call("result_destroy", C.byref(result))

    def _count(self, result: Handle) -> int:
        out = U64()
        self._lib.call("result_count", result, C.byref(out))
        return out.value

    def _at[T: C.Structure | C.Array](self, result: Handle, name: str, i: int, kind: type[T]) -> T:
        out = kind()
        self._lib.call("result_" + name + "_at", result, i, C.byref(out))
        return out

    @property
    def build_info(self) -> dict[str, Any]:
        with self._lock:
            self._require_open()
            return self._lib.build_info()

    def close(self) -> None:
        with self._lock:
            if self._handle:
                self._lib.call(self._destroy, C.byref(self._handle))

    def __del__(self) -> None:
        if getattr(self, "_handle", None):
            self.close()

    def __enter__(self) -> Self:
        with self._lock:
            self._require_open()
            return self

    def __exit__(self, *args: object) -> None:
        self.close()

    def __reduce_ex__(self, protocol: object):
        raise TypeError("native handle has exclusive ownership")

    def __copy__(self):
        raise TypeError("native handle has exclusive ownership")

    def __deepcopy__(self, memo: object):
        raise TypeError("native handle has exclusive ownership")
