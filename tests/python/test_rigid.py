import math

import pytest

from hibiki_physics import Kinematics, RigidBody, RigidBodyProperties, RigidNewtonConfig, RigidStepLoads


def test_discrete_fall_with_world_force():
    with RigidBody(RigidBodyProperties(mass=2), Kinematics(position=(1, 2, 3), linear_velocity=(2, 0, 0))) as body:
        loads = RigidStepLoads(gravity=(0, 0, -10), force=(0, 8, 0))
        for n in range(1, 10):
            d = body.step(0.1, loads)
            assert d.status == "Converged" and d.failure_stage is None
            assert d.final_gradient_infinity_norm == 0 and d.last_alpha is None
            assert d.trace == () and d.step_size == 0.1
            s = body.read_state()
            assert s.linear_velocity == pytest.approx((2, n * 0.4, -n))
            assert s.position == pytest.approx((1 + n * 0.2, 2 + n * (n + 1) * 0.02, 3 - n * (n + 1) * 0.05))
    with pytest.raises(RuntimeError):
        body.step(0.1)


def test_rotation_frames_and_failed_step_retry():
    q = math.sqrt(0.5)
    with RigidBody(
        RigidBodyProperties(mass=3, inertia=(0.545, 0, 0, 0, 1.1225, 0, 0, 0, 1.4225)),
        Kinematics(orientation=(0, 0, q, q), angular_velocity_world=(1, 0, 0)),
    ) as body:
        before = body.read_state()
        assert before.orientation == pytest.approx((0, 0, q, q))
        assert before.angular_velocity_body == pytest.approx((0, -1, 0))
        loads = RigidStepLoads(torque=(0.8, -1.3, 0.2))
        failed = body.step(1 / 60, loads, RigidNewtonConfig(max_iterations=0, record_trace=True))
        assert (failed.status, failed.failure_stage) == ("IterationLimit", "Direction")
        assert failed.last_alpha is None and body.read_state() == before
        diag = body.step(1 / 60, loads, RigidNewtonConfig(record_trace=True))
        assert diag.status == "Converged" and len(diag.trace) == diag.iterations > 0
        assert all(i.slope < 0 for i in diag.trace)
        assert body.read_state() != before


@pytest.mark.parametrize(
    "props",
    [RigidBodyProperties(mass=-1), RigidBodyProperties(inertia=(0.0,) * 9), RigidBodyProperties(inertia=(1.0,) * 8)],
)
def test_invalid_properties(props):
    with pytest.raises(ValueError):
        RigidBody(props)
