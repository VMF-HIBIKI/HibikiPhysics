import copy
import math
import pickle
from concurrent.futures import ThreadPoolExecutor
from dataclasses import replace
from threading import Barrier
from typing import cast

import pytest

from hibiki_physics import MOTION_SCALE, AdvanceTo, SceneConfig, StepBy, WorldConfig, compile_scene


def test_pending_input_and_boundaries():
    config = SceneConfig(worlds=(WorldConfig(), WorldConfig(velocity_scale=-2)), enabled_inputs=(MOTION_SCALE,))
    with compile_scene(config) as scene:
        assert scene.submit_input(0, MOTION_SCALE, 2).diagnostic is None
        invalid = scene.submit_input(0, MOTION_SCALE, 5).diagnostic
        assert invalid and invalid.code == "input.out_of_range"
        invalid = scene.submit_input(0, MOTION_SCALE, math.nan).diagnostic
        assert invalid and invalid.code == "input.non_finite"
        assert scene.advance(0, AdvanceTo(0)).status == "AlreadyAtTarget"
        assert scene.advance_all(StepBy(1))[0].status == "Accepted"
        assert scene.read_state(0).positions == ((2, 0, 0),)
        past = scene.advance(0, AdvanceTo(0))
        assert past.reason == "TargetInPast" and past.diagnostic
        assert (past.diagnostic.code, past.diagnostic.boundary_time, past.diagnostic.accepted_steps) == (
            "world.target_in_past",
            1,
            1,
        )
        scene.advance_all(StepBy(1))
        snapshot = scene.read_state(0)
        assert scene.read_state(1).positions == ((-4, 0, 0),)
    assert snapshot.positions == ((3, 0, 0),)
    scene.close()
    with pytest.raises(RuntimeError, match="closed"):
        scene.read_state(0)


@pytest.mark.parametrize("scheduler", ["sequential", "static", "work-stealing"])
def test_multipt_subset_matches_independent_world(scheduler):
    config = SceneConfig(
        reference_velocities=((1, 2, 3), (-3, 0, 2)),
        worlds=tuple(WorldConfig(((i, 0, 0), (0, i, 0)), i - 1) for i in range(3)),
        scheduler=scheduler,
    )
    with compile_scene(config) as scene, compile_scene(replace(config, worlds=(config.worlds[2],))) as single:
        assert scene.world_count == 3
        assert len(scene.selections) == 2
        start = scene.read_state(1)
        for _ in range(4):
            batch = scene.advance_batch([2, 0], StepBy(0.125))
            single.advance(0, StepBy(0.125))
            assert [v.world for v in batch] == [2, 0]
            assert scene.read_state(2) == single.read_state(0)
            assert scene.read_state(1) == start
        boundary = scene.read_state(0)
        assert scene.advance_batch([], StepBy(1)) == ()
        for indices, error in [([0, 0], ValueError), ([0, 3], IndexError), ([-1], IndexError)]:
            with pytest.raises(error):
                scene.advance_batch(indices, StepBy(1))
        for request in (StepBy(0), StepBy(math.nan), AdvanceTo(-1), AdvanceTo(math.inf)):
            with pytest.raises(ValueError):
                scene.advance_all(request)
        assert scene.read_state(0) == boundary


def test_mixed_reports():
    config = SceneConfig(
        reference_velocities=((1e308, 0, 0),), worlds=(WorldConfig(velocity_scale=0), WorldConfig(((1e308, 0, 0),)))
    )
    with compile_scene(config) as scene:
        before = scene.read_state(1)
        ok, rejected = scene.advance_all(StepBy(1))
        assert ok.status == "Accepted" and rejected.status == "Rejected"
        assert rejected.diagnostic and rejected.diagnostic.code == "world.state_not_finite"
        assert scene.read_state(1) == before


def test_construction_and_ownership():
    for config in (
        SceneConfig(worlds=()),
        SceneConfig(reference_velocities=()),
        SceneConfig(workers=2),
        SceneConfig(enabled_inputs=("absent",)),
        SceneConfig(reference_velocities=((1, 0, 0), (2, 0, 0))),
    ):
        with pytest.raises(ValueError):
            compile_scene(config)
    values = [[3.0, 0.0, 0.0]]
    config = SceneConfig(reference_velocities=cast(tuple[tuple[float, float, float], ...], values))
    scene = compile_scene(config)
    with pytest.raises(LookupError):
        with scene:
            values[0][0] = 100
            scene.advance(0, StepBy(1))
            assert scene.read_state(0).positions == ((3, 0, 0),)
            for clone in (copy.copy, copy.deepcopy, pickle.dumps):
                with pytest.raises(TypeError):
                    clone(scene)
            raise LookupError
    with pytest.raises(RuntimeError):
        scene.advance_all(StepBy(1))


def test_concurrent_advance_and_close():
    with compile_scene() as a, compile_scene() as b, ThreadPoolExecutor(4) as pool:
        futures = [pool.submit(scene.advance_all, StepBy(1)) for scene in (a, b) * 8]
        assert all(f.result()[0].status == "Accepted" for f in futures)
        assert a.read_state(0) == b.read_state(0)
        assert a.read_state(0).accepted_steps == 8
        gate = Barrier(2)

        def advance():
            gate.wait()
            try:
                return a.advance_all(StepBy(1))[0].accepted_steps
            except RuntimeError as exc:
                assert "closed" in str(exc)
                return None

        future = pool.submit(advance)
        gate.wait()
        a.close()
        assert future.result() in (9, None)
