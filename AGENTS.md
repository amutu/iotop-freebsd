# AGENTS.md

## What this is

A FreeBSD port of [iotop-c](https://github.com/Tomas-M/iotop) (the C rewrite of
Guillaume Chazarain's iotop), pinned to upstream version 1.33. The port landed
as a single commit (`a5076e4 port to FreeBSD`); everything above it is upstream
history. The goal is to keep the upstream code intact and layer FreeBSD support
on top with `#ifdef` branches, so future pulls from upstream stay mergeable.

## Commands

The Makefile is **GNU make** syntax (`patsubst`, `wildcard`, `ifdef`). FreeBSD's
base `make` (bmake) fails on it with "Invalid character in variable name".
Use `gmake` (port `devel/gmake`, installed at `/usr/local/bin/gmake`):

```sh
gmake                # build ./iotop (parallel: gmake -j $(sysctl -n hw.ncpu))
gmake re             # clean + build
gmake clean          # rm -rf bld iotop
gmake check          # upstream Linux test (tests/tests-opt-W.sh only)
gmake check-freebsd  # sh tests/run-freebsd.sh - the FreeBSD suite, needs root
gmake install        # strip + install to $(PREFIX)/sbin (default /usr)
gmake pv             # dump the resolved flags/probe results
gmake scan           # clang static analyzer (scan-build-23 by default)
gmake NO_FLTO=1      # build without LTO
gmake V=1            # verbose build output
```

Running the program usefully requires root (the byte counters come from
dtrace). `kldload dtraceall` is needed after boot; the modules do not survive
a reboot.

## Architecture

One binary, two data backends selected at compile time, two render views.

### Per-cycle data flow (shared)

`main.c` → `fetch_data(prev, only)` (xxxid_info.c) → per task
`nl_xxxid_info(tid, pid, stats, comm)` → `create_diff()` (views.c, computes
per-cycle deltas from cumulative counters) → `iotop_sort()` → view callback
(`view_batch_loop` in view_batch.c, or the curses loop in view_curses.c) →
sleep `params.delay_ms`, repeat until `stop_req` (set by SIGINT/SIGHUP/SIGQUIT/SIGTERM).

Process enumeration goes through `pidgen_cb()` (utils.c), which the backend
implements per platform. Task identity is the `(pid, tid)` pair; `same_task()`
in views.c matches tasks across cycles using the `exe` field plus a 1000 ms
`START_SLACK` on the start time.

### Linux backend (upstream, untouched)

taskstats netlink socket (xxxid_info.c + taskstats-v1{4,5}.h) for per-task
counters, `/proc/<pid>` for cmdline and process checks, `/proc/<pid>/`
delayacct for SWAPIN/IO, `ioprio(2)` syscall, `/proc/vmstat` for device-level
totals.

### FreeBSD backend (the port)

- **bsd_proc.c** — one `sysctl(KERN_PROC_ALL)` snapshot per cycle replaces the
  `/proc` walk; the array is kept alive for the whole cycle and released with
  `bsd_proc_release()`.
- **bsd_io.c** — byte counters from a long-running `dtrace(1)` child
  (`/usr/bin/stdbuf -o0 /usr/sbin/dtrace -q -n <script>`) that aggregates
  syscall-level bytes of regular-file descriptors only (read/write/pread/
  pwrite/*v family, plus aio via `aio_return`) per tid and prints aggregates
  once per tick. iotop reads the pipe, keeps running totals, drains stderr
  every cycle. Sockets (network io), pipes, fifos, ttys and device nodes are
  filtered out at the entry probe by walking
  `curthread->td_proc->p_fd->fd_files->fdt_ofiles[fd].fde_file->f_vnode->v_rl.resv1`
  (the 15.x kernel struct layout; older releases keep the vnode type in a
  `v_type` member, where the script fails to compile). sendfile is not counted
  at all: on FreeBSD it always sends a file out of a socket.
- **delayacct.c** — stubs returning "not available", which makes both views
  hide the SWAPIN and IO columns.
- **ioprio.c** — PRIO is derived from scheduling class + nice (the same formula
  Linux uses for tasks that never called `ioprio_set`); `set_ioprio` is an
  `ENOSYS` stub, so the `i` key shows a notice instead of the ionice dialog.
- **view_batch.c / view_curses.c** — no `/proc/vmstat`, so the device-level
  header lines (HEADER2_FORMAT) are not printed; the curses row 1 instead shows
  dtrace drop counts or a "backend exited, counters frozen" warning.

### tid mapping (non-obvious)

iotop assumes the main thread's tid equals the pid. FreeBSD gives every thread
its own id (pid 812 → tid 100123). `bsd_proc.c` hides this: it reports the pid
as the tid of the earliest-created thread of a process and keeps the kernel tid
(`ki_tid`) aside, because the dtrace counters are keyed by the kernel tid.
`bsd_io_prune()` runs before each enumeration so a dead task's counters are not
handed to a reused tid.

## Code conventions

- **C89**: the build uses `-std=gnu89`. No declarations after statements in a
  block, no C99 constructs. `//` comments are fine (compiler extension), and so
  are the designated initializers used upstream.
- `_GNU_SOURCE`/`_POSIX_C_SOURCE`/`_DEFAULT_SOURCE` are defined **only under
  `#ifdef __linux__`** (iotop.h, ucell.h): empty `_POSIX_C_SOURCE` definitions
  break arithmetic in FreeBSD headers. Do not move these defines out of the
  Linux guard.
- Everything is declared `inline` in the headers (iotop.h, ucell.h) and defined
  `inline` in the .c files. Follow that pattern for new functions.
- Tab indentation, `snake_case`, no spaces after `(`. Struct/enum naming:
  `xxxid_stats`, `xxxid_stats_arr`, `e_grtype`, `config_t`, `params_t`.
- Platform split style: wrap Linux code in `#ifdef __linux__`, provide the
  FreeBSD alternative in `#else /* __FreeBSD__ */`, closing with
  `#endif // __linux__`. Never edit the Linux path when adding FreeBSD support.
- Comments explain **why**, often at length about kernel behavior (see the
  block comments atop bsd_io.c, bsd_proc.c, xxxid_info.c). New files get the
  SPDX GPL-2.0-or-later header; port-added files also carry
  `Copyright (C) 2026  iotop FreeBSD port`.
- The version lives in `VERSION` in src/iotop.h; the Makefile greps it for
  `mkotar`.
- Makefile capability probes (`HAVE*` vars) filter out flags a compiler lacks;
  add new flags the same way rather than hardcoding them.

## Testing

FreeBSD suite: `tests/freebsd/t01..t12*.sh`, run via `sh tests/run-freebsd.sh`
(from the repo root) or `gmake check-freebsd`.

- Requires root (dtrace); exits 77 when not root — 77 means **skip**, not fail.
- Env: `IOTOP` (binary, default `./iotop`), `ONLY=t03-read.sh` (run one test),
  `IOTEST` (io helper, default `./iotest`), `TMPD`.
- Each test sources `tests/freebsd/common.sh` for helpers: `pass`, `fail`,
  `check <desc> <cmd...>`, `nonzero`, `within <got> <want> <pct>`,
  `last_bytes`, `sum_bytes`, `count_rows`, `need_root`, `make_file`, `finish`.
  A test exits 0 only if all its checks passed (`finish`).
- `tests/freebsd/iotest.c` is a deterministic io generator used by the tests
  (built by run-freebsd.sh): `iotest r|w <path> <total_bytes> <seconds>
  [threads] [linger] [go]`, `iotest s|a ...` for sendfile/aio modes, and
  `iotest n <total_bytes> <seconds> [linger] [go]` for pure socket io (no
  path argument). The `go` file is a gate the generator waits for (up to 30 s),
  so tests start the iotop sampler before the load begins.
- Negative assertions ("X is not counted") must be paired with a positive
  control in the same test file, so a dead dtrace backend cannot make them
  pass vacuously (see t10's aio phase and t12's phase 2).
- The upstream Linux test `tests/tests-opt-W.sh` also passes on FreeBSD (t08
  runs it; `gmake check` runs it directly). It checks `--debug-write` output
  with an isolated `XDG_CONFIG_HOME`.
- Config file handling: `~/.config/iotop/iotoprc` (XDG); `-W` writes options to
  it, `--debug-write` dumps to stdout. Tests set `XDG_CONFIG_HOME` to a temp dir
  to stay isolated.

There is no FreeBSD CI. The only workflow (`.github/workflows/codeql-analysis.yml`)
builds with plain `make` on ubuntu-latest.

## Gotchas

- **Use `gmake`, not `make`.** Base bmake cannot parse the Makefile.
- The dtrace backend:
  - stderr must be drained on **every** drain call; a full pipe buffer blocks
    dtrace itself and freezes the counters.
  - The child is killed by process group (`kill(-pid, SIGTERM)`) because
    `stdbuf` execs dtrace as a grandchild.
  - Counters undercount when dtrace reports drops ("dtrace: N drops on CPU");
    the total is shown in the UI / stderr.
  - A task that exits between samples loses its last incomplete sample.
  - Signals are installed **before** `nl_init()` because `nl_init` waits for the
    first dtrace counters (up to 500 ms warmup).
- Counter semantics: the numbers are syscall-level bytes of regular files
  only (disk io), reported in both DISK and VFS columns; there is no
  block-layer counter. Socket (network) io, pipes, fifos, ttys, device nodes
  and sendfile are not counted; aio results fetched via `lio_listio`
  bookkeeping are not counted; mmap io is not counted. Values lag up to one
  second (dtrace tick).
- The dtrace script classifies descriptors in the **entry** probes: the
  systrace provider sets arg0 and arg1 to the return value on `:return`
  probes, so the fd is gone there; the classification is cached in `self->`
  (per thread, safe because a signal handler cannot run between the two
  probes of one syscall). `dtrace_probe()` carries only five arguments -
  `arg5` and beyond read uninitialized stack memory; never reference them.
- The fd-table walk in the script (`fd_files->fdt_ofiles[fd].fde_file`) is
  deliberately lockless and SMR-stale-tolerant: worst case is a temporary
  misclassification, never a fault (all kernel heap memory stays mapped).
- dtrace has **no `curproc` variable** - reach the kernel structures through
  `curthread->td_proc->...`. A script that fails to compile kills the dtrace
  child; when the child dies after the 500 ms warmup window the failure only
  shows up as frozen counters (the child's stderr is captured but not
  printed). Before touching the script, compile-check it without root:
  extract `DTRACE_SCRIPT` (expand the macro in a scratch program) and run
  `dtrace -G -s script.d -o /tmp/x.o` - it type-checks the script; the final
  ld step then fails with an i386/x86-64 mismatch even for trivial scripts
  (a -G artifact on this system), so only watch for "failed to compile".
- D string `==` works in probe **predicates** (`/execname == "ls"/`) but not
  inside clause expressions: `probemod == "aio_read"` compiled yet evaluated
  false for every probe, silently sending the aio read bytes to the write
  counter. Pick such per-probe values from separate one-probe clauses.
- `system_checks()` loads the dtrace kernel modules automatically
  (`kldload dtraceall`) when `/dev/dtrace/dtrace` is missing; the dtrace
  module creates that node itself at load time (`make_dev` in
  dtrace_load.c), so no settling wait is needed after kldload returns.
- `read_cmdline` on FreeBSD reads `kern.proc.args` and must map a tid to its
  process first (`bsd_proc_pid_of`), since argv is per process.
- `exe_id()` in xxxid_info.c hashes `ki_start` + `ki_comm` (FNV-1a) to detect
  exec/tid-reuse; `ki_start` alone survives execve.
- The repo root contains an untracked `iotop~` (a root-owned binary backup) —
  leave it alone; `iotop` and `bld/` are gitignored.
- `debian/` and `fedora/` are upstream Linux packaging; the port does not touch
  them. `iotop.8` carries a "NOTES ON FREEBSD" section documenting the
  counter limitations — keep it in sync if counter behavior changes.
- Commit messages in this repo are short imperative sentences describing the
  change ("Keep the values in their 7 columns"), not conventional-commit style.