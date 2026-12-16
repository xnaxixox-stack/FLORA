#!/bin/sh
# Build FLORA with fm1-base (base/): ./build.sh [build.py options], e.g. ./build.sh --host, ./build.sh --release 0.1
set -e
cd "$(dirname "$0")"
PY="${PYTHON:-python3}"
[ -x base/.venv/bin/python ] && PY=base/.venv/bin/python
exec "$PY" base/tools/build.py app "$@"
