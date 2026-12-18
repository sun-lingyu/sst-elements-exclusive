#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
cfg=${SST_ROOT:?Set SST_ROOT to the SST installation prefix}/bin/sst-config
g++ $("$cfg" --ELEMENT_CXXFLAGS) -std=c++17 -O2 -fPIC -shared "$here/probe.cc" \
    $("$cfg" --ELEMENT_LDFLAGS) -o "$out/libvictimtest.so"
export SST_LIB_PATH="$out:$SST_ROOT/lib/sst-elements-library${SST_LIB_PATH:+:$SST_LIB_PATH}"
TEST_CPU_ENDPOINT=0 timeout 45 "$SST_ROOT/bin/sst" "$here/probe.py" | tee "$out/results.log"
grep -q 'PASS Exclusive StandardMem' "$out/results.log"
TEST_CPU_ENDPOINT=1 timeout 45 "$SST_ROOT/bin/sst" "$here/probe.py" | tee "$out/endpoint.log"
grep -q 'PASS functional endpoint' "$out/endpoint.log"
TEST_MIXED=1 timeout 45 "$SST_ROOT/bin/sst" "$here/probe.py" | tee "$out/mixed.log"
grep -q 'PASS mixed replacement' "$out/mixed.log"
if TEST_MIXED=2 timeout 45 "$SST_ROOT/bin/sst" "$here/probe.py" >"$out/invalid.log" 2>&1; then
    echo "An invalid requester crossed the physical split" >&2
    exit 1
fi
grep -q 'requester/window mismatch' "$out/invalid.log"
echo "PASS mixed window rejection"
