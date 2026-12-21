#!/usr/bin/env python3
"""Prints the components whose simulator tests `make test-sim` runs, space separated.

That is every component of the configured build that has a comp/<name>/test-sim directory, plus every component whose
tests bring their own fixed configuration (a test-sim/*_test_cfg.h), since those do not depend on which spacecraft was
configured. Without the second rule, a component that no spacecraft in the default mission flies would never be tested.
"""
import pathlib
import sys

import yaml

ROOT = pathlib.Path(__file__).resolve().parent.parent


def components(root: pathlib.Path = ROOT) -> list[str]:
    build_yaml = root / "build" / "build.yaml"
    config = yaml.safe_load(build_yaml.read_text()) if build_yaml.exists() else {}
    spacecraft = config.get("spacecraft_cfg") or {}
    listed = (spacecraft if "components" in spacecraft else config.get("mission_cfg") or {}).get("components", [])
    names = [c["name"] for c in listed if "name" in c]
    names += sorted(p.parent.parent.name for p in (root / "comp").glob("*/test-sim/*_test_cfg.h"))
    return [n for n in dict.fromkeys(names) if (root / "comp" / n / "test-sim").is_dir()]


if __name__ == "__main__":
    print(" ".join(components()))
    sys.exit(0)
