#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../../.."
python3 -B native/tests/bem_import/manifest_test.py
python3 -B native/tests/bem_import/run_state_tests.py "$@"
