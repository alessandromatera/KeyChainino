#!/bin/bash
# Build tools/level_dump.cpp against the shared sources (host build) and run it.
#   tools/level_dump.sh [-p] [GAME ...]     from anywhere (-p: physical levels); built by make into build/host/
set -e
cd "$(dirname "$0")/.."
make -s build/host/level_dump
build/host/level_dump "$@"
