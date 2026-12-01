"""Read an installed consumer's JSONL using only the Python standard library."""

import json
import math
import re
import subprocess
import sys
import tempfile
from pathlib import Path
from unittest import TestCase

expect = TestCase()

MINIMAL = (
    b'{"version":1,"type":"scene","world_count":"2","entities":["ball"],"geometry":'
    b'[{"id":"ball.surface","entity":"ball","local":{"p":[0,0,0],"q":[0,0,0,1]},'
    b'"shape":{"kind":"sphere","radius":0.5}}]}\n'
    b'{"version":1,"type":"frame","world":"1","time":0.25,"accepted_steps":"1",'
    b'"poses":[{"entity":"ball","pose":{"p":[1,0,0],"q":[0,0,0,1]}}],"contacts":null,"events":[]}\n'
)
IDENTITY = {"p": [0, 0, 0], "q": [0, 0, 0, 1]}


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate JSON key {key}")
        result[key] = value
    return result


def reject_constant(value):
    raise ValueError(f"nonfinite JSON constant {value}")


def records(data):
    expect.assertTrue(data.endswith(b"\n") and b"\r" not in data)
    return [
        json.loads(line.decode("utf-8"), object_pairs_hook=unique_object, parse_constant=reject_constant)
        for line in data[:-1].split(b"\n")
    ]


def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def world_position(pose, local_position):
    xyz, w = pose["q"][:3], pose["q"][3]
    first = cross(xyz, local_position)
    second = cross(xyz, first)
    return [p + v + 2 * (w * u + t) for p, v, u, t in zip(pose["p"], local_position, first, second, strict=True)]


def generate(executable, directory, mode):
    path = directory / "fixture.jsonl"
    subprocess.run([executable, mode, path], cwd=directory, check=True)
    return path.read_bytes()


def roundtrip(executable, directory):
    expect.assertEqual(generate(executable, directory, "minimal"), MINIMAL)
    data = generate(executable, directory, "fixture")
    expect.assertEqual(data, generate(executable, directory, "fixture"))
    check_fixture(data)


def check_fixture(data):
    expect.assertTrue(b"\\b" not in data and b"\\f" not in data and b"\\u0008\\u000c\\u0000" in data)
    expect.assertFalse(re.search(rb"e(?:\+|-?0\d)", data))
    expect.assertNotIn(b'"value":-0', data)
    scene, frame, absent, empty = records(data)
    expect.assertTrue(scene["type"] == "scene" and scene["version"] == 1 and scene["world_count"] == "3")
    expect.assertEqual(scene["entities"], ["body", "ground"])
    geometry = scene["geometry"]
    expect.assertEqual([g["id"] for g in geometry], ["ball", "box", "plane", "region", "capsule", "cylinder", "mesh"])
    expect.assertEqual([g["entity"] for g in geometry], ["body", "body", "ground", "ground", "body", "body", "ground"])
    expect.assertEqual(geometry[0]["local"], {"p": [1, 0, 0], "q": [0, 0, 0, 1]})
    expect.assertTrue(all(g["local"] == IDENTITY for g in geometry[1:]))
    expect.assertEqual(
        [g["shape"] for g in geometry],
        [
            {"kind": "sphere", "radius": 0.5},
            {"kind": "box", "half_extents": [1, 2, 3]},
            {"kind": "plane"},
            {"kind": "half_space"},
            {"kind": "capsule", "radius": 0.25, "half_cylinder_length": 0},
            {"kind": "cylinder", "radius": 0.75, "half_height": 2},
            {"kind": "triangle_mesh", "vertices": [[0, 0, 0], [2, 1, 0], [0, 3, 4]], "faces": [[2, 0, 1]]},
        ],
    )
    expect.assertTrue(all(type(index) is int for index in geometry[-1]["shape"]["faces"][0]))
    expect.assertTrue(frame["version"] == 1 and frame["type"] == "frame")
    expect.assertTrue(frame["world"] == "0" and frame["accepted_steps"] == str(2**64 - 1) and frame["time"] == 0)
    expect.assertEqual([p["entity"] for p in frame["poses"]], ["ground", "body"])
    poses = {p["entity"]: p["pose"] for p in frame["poses"]}
    expect.assertEqual(poses["ground"], IDENTITY)
    body = poses[geometry[0]["entity"]]
    expect.assertEqual(body["p"], [10, 0, 0])
    origin = world_position(body, geometry[0]["local"]["p"])
    expect.assertLess(math.dist(origin, [10, 1, 0]), 1e-12)
    expect.assertEqual(
        frame["contacts"],
        [
            {
                "entity_a": "body",
                "entity_b": "ground",
                "point": [1, 2, 3],
                "normal": [0, 0, 1],
                "gap": -0.25,
                "tangent_force": [sys.float_info.max, 0, 0],
                "state": None,
            },
            {
                "entity_a": "ground",
                "entity_b": "body",
                "point": [0, 0, 0],
                "normal": [1, 0, 0],
                "gap": 0,
                "tangent_force": None,
                "state": "sticking",
            },
        ],
    )
    expect.assertEqual(
        frame["events"],
        [
            {
                "source": "solver",
                "code": "contact",
                "message": '"\\\n\r\t\b\f\0:雪',
                "metrics": [
                    {"name": "tiny", "unit": "m", "value": math.ulp(0.0)},
                    {"name": "large", "unit": "N", "value": sys.float_info.max},
                    {"name": "next", "unit": "1", "value": math.nextafter(1.0, 2.0)},
                    {"name": "zero", "unit": "1", "value": 0},
                ],
            }
        ],
    )
    expect.assertEqual(absent, (frame | {"contacts": None, "events": []}))
    expect.assertEqual(empty, (frame | {"contacts": [], "events": []}))


def external(executable, directory):
    path = directory / "example.jsonl"
    subprocess.run([executable, path], cwd=directory, check=True)
    data = subprocess.check_output([executable], cwd=directory)
    expect.assertEqual(path.read_bytes(), data)
    check_example(data)


def check_example(data):
    scene, *frames = records(data)
    expect.assertTrue(scene["world_count"] == "2" and scene["entities"] == ["ball"])
    ball = scene["geometry"][0]
    expect.assertTrue(ball["id"] == "ball.surface" and ball["shape"] == {"kind": "sphere", "radius": 0.5})
    expect.assertEqual([(f["world"], f["time"], f["accepted_steps"]) for f in frames], [("1", 0, "0"), ("1", 0.5, "1")])
    for frame, expected_x in zip(frames, [10, 11], strict=True):
        poses = {p["entity"]: p["pose"] for p in frame["poses"]}
        expect.assertEqual(world_position(poses[ball["entity"]], ball["local"]["p"]), [expected_x, 0, 0])
        expect.assertTrue(frame["contacts"] is None and frame["events"] == [])


def optimized_rejection(fixture, example, directory):
    # Each mutation preserves valid JSON and the record count. Only a semantic check can reject it.
    data = generate(fixture, directory, "fixture")
    wrong_count = data.replace(b'"world_count":"3"', b'"world_count":"7"')
    expect.assertNotEqual(data, wrong_count)
    with expect.assertRaises(AssertionError):
        check_fixture(wrong_count)

    data = subprocess.check_output([example], cwd=directory)
    wrong_position = data.replace(b'"p":[11,0,0]', b'"p":[12,0,0]')
    expect.assertNotEqual(data, wrong_position)
    with expect.assertRaises(AssertionError):
        check_example(wrong_position)


if __name__ == "__main__":
    mode, *programs = sys.argv[1:]
    with tempfile.TemporaryDirectory() as temp:
        runners = {"roundtrip": roundtrip, "external": external, "optimized_rejection": optimized_rejection}
        runners[mode](*(Path(program).resolve() for program in programs), Path(temp))
