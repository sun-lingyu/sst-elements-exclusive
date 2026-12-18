# Per-stream metadata and accounting

Use `DataStream::Requests<StandardMem>::Read`, `Write` and `Flush` in place
of the corresponding endpoint request with an extra initial `StreamTag`
argument. StandardInterface copies both 16-bit fields onto MemEvent,
checks the original tag at completion and returns a tagged response.
No StandardMem flags, virtual addresses or instruction fields are repurposed.
Rebuild Elements and its users together after changing MemEvent layout.

Requester zero denotes untagged events. Stream zero is the default for an
unmatched physical address. Each device chooses its own policy fallback.
Config accepts whitespace-separated integer records, decimal or lowercase
`0x` prefix, with `#` comments.

```text
range 1 0x100000 0x4000 65535
policy 1 65535 1
policy 2 65535 0
```

`range REQUESTER BASE SIZE STREAM` maps a nonempty half-open interval
of physical bytes. Reject wrapping, overlap and boundaries that split
64-byte lines. `policy REQUESTER STREAM BYPASS` accepts 0 or 1. A policy
is immutable for the run. The endpoint implements the protocol-specific
bypass operation before issuing the request. Tags alone do not alter routing.

Use one SST worker per process. The standard interface exposes its ledger
through the Port interface. Demand statistics count completed endpoint
fragments and cache lookups, including independent MSHR waiters. The
incoherent endpoint and exclusive victim controllers retain the allocating
stream until replacement, promotion or invalidation. Controller bytes count
logical reads and writes submitted to the backend, including flush payloads.
Backend burst splitting and scheduler acceptance are separate measurements.
No cross-rank aggregation or live checkpoint of the ledger is provided.

Run `c++ -std=c++17 -Wall -Wextra -Werror test.cc -o /tmp/stream-test && /tmp/stream-test`
from this directory to check range, policy and ownership semantics.
