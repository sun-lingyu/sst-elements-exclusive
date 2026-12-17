#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
cfg=${SST_ROOT:?Set SST_ROOT to the SST installation prefix}/bin/sst-config
g++ $("$cfg" --ELEMENT_CXXFLAGS) -std=c++17 -O2 -fPIC -shared "$here/probe.cc" \
    $("$cfg" --ELEMENT_LDFLAGS) -o "$out/libvictimtest.so"
export SST_LIB_PATH="$out:$SST_ROOT/lib/sst-elements-library${SST_LIB_PATH:+:$SST_LIB_PATH}"
timeout 45 "$SST_ROOT/bin/sst" "$here/probe.py" | tee "$out/results.log"
grep -q 'PASS Exclusive StandardMem' "$out/results.log"
