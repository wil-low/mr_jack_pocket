#!/bin/sh
# Build and run the host-side tests against the sketch's core logic
# (plan step 11 harness; grown step by step — see tests/test_core.cpp).
set -e
cd "$(dirname "$0")"
CXX=${CXX:-g++}
$CXX -std=c++17 -Wall -Wextra -I ../src/gamebuino/mjp \
    test_core.cpp ../src/gamebuino/mjp/core.cpp -o /tmp/mjp_tests
/tmp/mjp_tests