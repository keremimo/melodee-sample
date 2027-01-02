#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2027 Markus Sunela
# Builds Melodee for a desktop Linux host into build-host/: ./build-host.sh [make options].
set -eu
cd "$(dirname "$0")"
[ -f base/base.mk ] && [ -f core/core.mk ] || git submodule update --init
python3 tools/dependencies.py
# An empty plug-in support pack (its build needs docker): a host runs no 32-bit bridge.
mkdir -p build-host
[ -f build-host/plugin-support.pack ] || : > build-host/plugin-support.pack
make -j"$(nproc)" "$@" HOST_BUILD=1 TARGET=build-host/melodee OBJDIR=build-host/obj GEN=build-host/gen \
    PLUGIN_PACK=build-host/plugin-support.pack
