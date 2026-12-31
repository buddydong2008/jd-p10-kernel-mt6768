#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Identify JD P10 BSP source and optional features. Read-only, no Git/network."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
MANIFEST = json.loads((HERE / "bsp-files.json").read_text(encoding="utf-8"))
STATES = ("k342", "bsp", "integrated")
FEATURES = MANIFEST["features"]
PROFILES = ("base", *FEATURES, "all")


def oid(path):
    if path.is_symlink():
        return "unexpected-link"
    try:
        raw = path.read_bytes()
    except FileNotFoundError:
        return None
    h = hashlib.sha1(("blob %d\0" % len(raw)).encode("ascii"))
    h.update(raw)
    return h.hexdigest()


def inspect(root):
    if not (root / "Makefile").is_file() or not (root / "drivers").is_dir():
        raise ValueError("expected the top of a Linux source tree")
    rows = MANIFEST["files"]
    actual = {p: oid(root / p) for p in rows}
    groups = {}
    delta = {}
    for p, row in rows.items():
        group = row[0]
        if group not in groups:
            groups[group] = set(STATES)
        match = {s for s, expected in zip(STATES, row[1:]) if actual[p] == expected}
        groups[group].intersection_update(match)
        if "integrated" not in match:
            delta[p] = sorted(match) or ["modified-or-missing"]
    common = set(STATES).intersection(*groups.values())
    state = next(iter(common)) if len(common) == 1 else "mixed"
    # Separate archives from active code. A downstream tree may drop docs.
    source = set(STATES).intersection(*(v for k, v in groups.items()
                                        if k != "archives"))
    return {
        "state": state,
        "source": next(iter(source)) if len(source) == 1 else "mixed",
        "groups": {g: [s for s in STATES if s in same] or ["mixed"]
                   for g, same in sorted(groups.items())},
        "checked_files": len(rows),
        "different_from_integrated": delta,
    }


def switches(profile):
    return {key: ("y" if profile in ("all", group) else "n")
            for group, keys in FEATURES.items() for key in keys}


def config_values(path):
    values = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        enabled = re.fullmatch(r"CONFIG_(\w+)=(.*)", line)
        disabled = re.fullmatch(r"# CONFIG_(\w+) is not set", line)
        if not (enabled or disabled):
            continue
        key = (enabled or disabled).group(1)
        if key in values:
            raise ValueError("duplicate CONFIG_" + key)
        values[key] = enabled.group(2) if enabled else "n"
    if not values:
        raise ValueError("no Kconfig assignments in " + str(path))
    return values


def config_status(path, profile):
    values = config_values(path)
    expect = dict(MANIFEST["baseline"])
    options = switches("all")
    if profile:
        expect.update(switches(profile))
    errors = []
    for key, wanted in expect.items():
        found = values.get(key, "n")
        if found != wanted:
            errors.append("CONFIG_%s=%s (expected %s)" % (key, found, wanted))
    return {"profile": profile or "report",
            "enabled": [key for key in options if values.get(key) == "y"],
            "errors": errors}


def build_inputs(root):
    fw = MANIFEST["firmware"]
    file = root / fw["path"]
    errors = []
    if not (root / "drivers/kernelsu/Kconfig").is_file():
        errors.append("missing drivers/kernelsu/Kconfig")
    if not file.is_file():
        errors.append("missing " + fw["path"])
    elif hashlib.sha256(file.read_bytes()).hexdigest() != fw["sha256"]:
        errors.append("unexpected SHA-256 for " + fw["path"])
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=HERE.parents[2])
    parser.add_argument("--expect", choices=STATES, help="fail if files do not match")
    parser.add_argument("--config", type=Path, help="read final .config after olddefconfig")
    parser.add_argument("--profile", choices=PROFILES, help="also enforce exact switches")
    parser.add_argument("--build-inputs", action="store_true", help="check Kconfig and touch firmware")
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--fragment", choices=PROFILES, help="only print a feature fragment")
    args = parser.parse_args()
    if args.fragment:
        if args.config or args.profile or args.expect or args.build_inputs or args.json:
            parser.error("--fragment must be used alone")
        for key, state in switches(args.fragment).items():
            print("CONFIG_%s=y" % key if state == "y" else "# CONFIG_%s is not set" % key)
        return 0
    if args.profile and not args.config:
        parser.error("--profile needs --config")
    report = inspect(args.root)
    failures = []
    if args.expect and report["state"] != args.expect:
        failures.append("expected " + args.expect + " file set")
    if args.config:
        report["config"] = config_status(args.config, args.profile)
        failures.extend(report["config"]["errors"])
    if args.build_inputs:
        report["input_errors"] = build_inputs(args.root)
        failures.extend(report["input_errors"])
    report["failures"] = failures
    if args.json:
        print(json.dumps(report, indent=2, sort_keys=True))
    else:
        print("files=%s source=%s checked=%d" %
              (report["state"], report["source"], report["checked_files"]))
        for group, states in report["groups"].items():
            print("%-12s %s" % (group, "/".join(states)))
        if report["state"] == "mixed":
            for path, matches in report["different_from_integrated"].items():
                print("%s  %s" % ("/".join(matches), path))
        if args.config:
            print("enabled:", " ".join(report["config"]["enabled"]) or "(none)")
        for error in failures:
            print("FAIL:", error, file=sys.stderr)
    return int(bool(failures))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError) as exc:
        sys.exit(str(exc))
