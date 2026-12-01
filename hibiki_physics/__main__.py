"""Run with python -m hibiki_physics."""

import argparse
import json
import sys
from pathlib import Path

from ._config import Config, check_identity, extract_world, normalize
from .experiments import REGISTRY, run, write_report


def _read(path: Path) -> Config:
    obj = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(obj, dict):
        raise ValueError("config: expected a JSON object")
    if "config" in obj:
        if type(obj.get("schema_version")) is not int or obj["schema_version"] != 1:
            raise ValueError("schema_version: unsupported report")
        config = obj["config"]
        if not isinstance(config, dict):
            raise ValueError("config: expected a JSON object")
        check_identity(obj.get("experiment"), {"id": config.get("experiment"), "revision": 1}, "experiment")
        obj = config
    if type(obj.get("config_version")) is not int or obj["config_version"] != 1:
        raise ValueError("config_version: expected version 1")
    return obj


def main() -> int:
    parser = argparse.ArgumentParser(prog="python -m hibiki_physics")
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("list", help="list built-in experiments")
    cmd = sub.add_parser("run", help="run a built-in experiment or replay a JSON archive")
    src = cmd.add_mutually_exclusive_group(required=True)
    src.add_argument("experiment", choices=REGISTRY, nargs="?")
    src.add_argument("--config", type=Path)
    cmd.add_argument("--output", type=Path, required=True)
    cmd.add_argument("--extract-world", type=int, metavar="INDEX")
    for flag, kind in (("dt", float), ("steps", int), ("workers", int), ("worlds", int), ("scheduler", str)):
        cmd.add_argument("--" + flag, type=kind, default=argparse.SUPPRESS)
    args = vars(parser.parse_args())
    if args.pop("command") == "list":
        for name in REGISTRY:
            print(name)
        return 0
    output = args.pop("output")
    world = args.pop("extract_world")
    path = args.pop("config")
    name = args.pop("experiment")
    try:
        obj = _read(path) if path else {}
        name = obj.get("experiment", name)
        if not isinstance(name, str) or name not in REGISTRY:
            raise ValueError(f"experiment: unknown id {name!r}")
        config = normalize(REGISTRY[name].defaults(), obj, args)
        if world is not None:
            config = extract_world(config, world)
    except (ValueError, OSError, TypeError) as exc:
        parser.error(str(exc))
    try:
        report = run(config, output)
        write_report(output, report)
    except (OSError, ValueError) as exc:
        print(f"{output}: {exc}", file=sys.stderr)
        return 1
    print(f"{output}: {report['summary']['stop_reason']}")
    if "error" in report:
        print(report["error"]["message"], file=sys.stderr)
        if report["error"]["category"] == "ValueError" and report["error"]["stage"] == "initialize":
            return 2
    return 0 if report["summary"]["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
