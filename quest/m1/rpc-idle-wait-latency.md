# [S] Wake SyncRunFor on first RPC instead of sleeping the full 1 ms slice

## Goal

`carla::rpc::Server::SyncRunFor` preserves the idle CPU savings of
`patches/rpc-idle-wait.patch` while waking immediately on arriving RPCs,
eliminating the ~0.7–1.2 ms synchronous tick RPC latency overhead.

## Plan

Settled in the 2026-12-25 audit (maintainer authorized decisions):

- In `patches/rpc-idle-wait.patch` (`LibCarla/source/carla/rpc/Server.h`),
  replace `_sync_io_context.run_for(duration.to_chrono())` with:
  1. `auto work = boost::asio::make_work_guard(_sync_io_context);`
  2. `_sync_io_context.reset();`
  3. `_sync_io_context.run_one_for(duration.to_chrono());` (blocks up to
     `duration` when idle, returns as soon as the first RPC handler runs)
  4. `work.reset(); _sync_io_context.poll();` (drains any additional ready
     handlers queued in the same arrival burst without sleeping again).
- Extend `LibCarla/source/test/client/test_rpc.cpp` with a test proving a
  posted RPC wakes a long slice (e.g. 50 ms) promptly instead of waiting out
  the full duration, alongside the existing `idle_sync_slice_waits_for_work`
  regression.
- Re-measure synchronous tick RPC latency and idle CPU and update `README.md`'s
  table.

Public API: none. Wire: none.
