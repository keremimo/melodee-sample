#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Fetch the pinned dependencies into ignored build/deps: JUCE (through the
base's tools/dependencies.py) and Melodee's own (src/melodee/dependencies.py).
"""
from pathlib import Path
import importlib.util

ROOT = Path(__file__).resolve().parents[1]


def load_dependencies(path, name):
    if not path.is_file():
        raise SystemExit(f"{path} is missing: run git submodule update --init")
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


if __name__ == "__main__":
    load_dependencies(ROOT / "base/tools/dependencies.py", "sample_base_dependencies").prepare(ROOT)
    load_dependencies(ROOT / "src/melodee/dependencies.py", "melodee_dependencies").prepare(ROOT)
