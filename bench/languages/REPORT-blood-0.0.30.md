# Blood 0.0.30 trial for WiderPro's hot loops (2027-01-01)

## Verdict
Wait. Blood gives no speed that C++ or Rust cannot give at the same CPU level, and it cannot yet be
built for every platform WiderPro ships. Do not add it to the product now.

## Speed
Median / p95 in ms, 41 interleaved runs, pinned to 2 cores of a shared 4-core machine. All nine
builds produced identical bytes for all three kernels (1 and 2 threads). "v3" = -march=x86-64-v3
(Haswell, AVX2); "base" = plain x86-64, which is what WiderPro ships today.

| 1 thread | CPU needed | blur 800x3200, r8, 3 passes | diff+RLE 256x256 | fill 470 shapes |
|---|---|---|---|---|
| Blood default (wrapping) | v3 | 53.7 / 55.5 | 0.041 / 0.044 | 76.9 / 78.6 |
| Blood, overflow checks on | v3 | 72.6 / 73.8 | 0.042 / 0.044 | 89.4 / 93.2 |
| Blood BLOOD_CPU=generic | base | 66.4 / 67.3 | 0.043 / 0.046 | 76.0 / 77.8 |
| Rust, repo release profile | base | 58.9 / 61.3 | 0.039 / 0.041 | 69.0 / 79.8 |
| Rust, v3 | v3 | 47.9 / 49.8 | 0.039 / 0.040 | 60.9 / 80.6 |
| g++ -O3 | base | 59.4 / 61.7 | 0.038 / 0.041 | 62.1 / 71.6 |
| g++ -O3 v3 | v3 | 53.8 / 57.0 | 0.039 / 0.041 | 64.7 / 66.9 |
| clang++ -O3 | base | 58.9 / 60.8 | 0.037 / 0.039 | 59.8 / 61.5 |
| clang++ -O3 v3 | v3 | 49.4 / 51.0 | 0.038 / 0.039 | 43.1 / 44.9 |

| 2 threads (noisy: other work on the machine) | blur median / p95 / best | fill median / p95 / best |
|---|---|---|
| Blood default | 57.9 / 94 / 40.8 | 75.2 / 117 / 41.2 |
| Blood generic | 73.4 / 106 / 46.4 | 74.2 / 108 / 42.9 |
| Rust repo | 75.5 / 110 / 45.3 | 67.0 / 108 / 33.2 |
| Rust v3 | 63.2 / 83 / 34.1 | 59.0 / 88 / 28.9 |
| clang v3 | 66.3 / 93 / 37.2 | 39.6 / 53 / 20.2 |

Against Rust v3, Blood is 12 % slower on blur, 26 % on fill, 6 % on diff. Against what ships today
(Rust base), Blood's default is 9 % faster on blur only, and that is the AVX2 flag: Rust with the same
flag is 19 % faster. Blood built for any x86-64 is 10-13 % slower than today's Rust on all three.
Kernels are plain loops in every language (no hand SIMD). The blur's vertical pass differs from the
app's (row sums from a copy instead of 64-wide column bands), the same in all three.

## Memory, size, build time
| | Blood | Rust | C++ |
|---|---|---|---|
| Extra memory, blur, 1 / 2 threads (MB) | 10.2 / 20.7 | 9.9 / 10.3 | 9.9 / 10.2 |
| Extra memory, fill, 2 threads (kB, stays flat over 100 calls) | 800 | 380 | 284 |
| Shared library, stripped (kB) | 452 | 358 | 27-31 |
| Static library (MB) | 2.0 | 8.5 | - |
| Build from nothing (s, 2 jobs) | 11.3-13.6 | 4.3 | 1.3 |
| After a one-line change (s) | 7.7 (0.4 no change) | 4.7 | 1.3 |
Compiler download 136 MB, 246 MB unpacked; build peak 240 MB RAM.

## Shipping checks (linux-x64, tested)
- C interface: works. `--emit-header` writes a clean header; cdylib and staticlib both link.
- One process with the Rust staticlib, C++ and Qt 6.4 (system Qt, not the app's 6.8): works, no
  symbol clash, 64 of 64 Qt thread-pool calls equal, 2 concurrent callers x 200 equal.
- Errors: index out of range, overflow and overlapping slices do NOT crash. The call returns 0 and
  `blood_last_trap_code()` is set (4, 1, 9). A void kernel then leaves a half-done picture silently
  unless the caller checks after every call. Blood cannot catch and continue inside the library.
  Not tested: a trap inside a worker thread, and what a trapped call leaks.
- Rust panic caught in Rust and C++ exceptions still work beside it.
- Threads: starts its own pool on first parallel call (1 thread extra with BLOOD_THREADS=2), which
  stays. It is not Qt's pool; width is set by an environment variable. 500 short foreign threads
  without `blood_thread_enter/leave`: +536 kB; with them: 0.
- Run time: needs only libc and ld. glibc 2.34 here (built on 2.39; Rust built here needs 2.34 too).
- CPU: default needs Haswell/AVX2 (would die with an illegal instruction on older PCs). Use
  BLOOD_CPU=generic to match WiderPro (no ymm instructions; checked by disassembly, not run on old hardware).
- Static lib exports 1683 runtime symbols besides ours; `--rt-prefix` is meant to hide them (untried).

## Platforms
| Target | Tried from Linux x64 | What docs / CI say |
|---|---|---|
| linux-x64 | built, run | CI, release binary |
| linux-arm64 | staticlib built (aarch64 objects, not run); cdylib fails: `ld.lld: error: cannot open crti.o` (no arm64 sysroot) | release CI |
| windows-x64 | cdylib fails: `lld-link: error: could not open 'kernel32.lib'` (also msvcrt, ucrt...); staticlib refused: "supported for arm64 Apple and Linux/Android ELF targets only" | experimental; native build needs VS Build Tools + clang; DLL only |
| windows-arm64 | same missing-library error | cross-compile only, not in CI |
| macos-x64 | cdylib fails: `/usr/bin/ld: unrecognised emulation mode` (needs a Mac); staticlib refused | cross-compile only, no CI |
| macos-arm64 | same, needs a Mac | CI, release binary |
A Windows DLL probably needs a Windows builder (or the MSVC SDK libraries on Linux, not tried).
macOS universal would mean a dylib lipo'd from two builds, one of them untested upstream.

## Maturity
- Self-declared early pre-alpha, no compatibility before 1.0.
- Breaking-change bullets: 0.0.21: 12, 22: 16, 23: 21, 24: 16, 26: 7, 30: 4; 0.0.27 removed 41 and
  changed 297 signatures. Next version in the clone (2027.1.1) already has a migration file.
- Met today: the release says `std.tasks.PoolTasks`; the clone's main branch and its docs say
  `std.tasks.Tasks.Live`, which the release rejects ("unknown layer").
- Code an outsider writes first does not compile: no `let x: mut [T]` views, no `.min` on u64.
- Release dates not checked: the GitHub API is not enabled for this session (403).
- Licence MIT; std carries MIT/BSD/Apache notices (THIRD-PARTY-NOTICES.md). Fine with WiderPro.

## What would be a real gain instead (measured here, no new language)
- AVX2 code chosen at run time for the blur: Rust 19 %, clang 16 %, g++ 9 % faster.
- The fill loop: clang v3 43 ms against g++ base 62 ms. Compiler flags matter more than language.
Measured on these trial kernels, not on the app's own rendering path.

## If the owner wants Blood in anyway
Smallest safe form: one kernel (blur) behind `-DWP_WITH_BLOOD=ON`, OFF by default, Linux x64 only;
compiler pinned to 0.0.30 by SHA-256 (634709a5...1ab); BLOOD_CPU=generic (accepting it is slower);
Rust stays the default and the fallback; check `blood_last_trap_code()` after each call; a test
compares both outputs byte for byte. It would be a demonstration, not a speed-up.
Look again when all are true: a Windows DLL built in CI for x64 and ARM64, macOS x64 tested, a
release promising compatibility, and a re-run of `kernels/run.sh` that beats Rust at equal CPU.

## Files (kernels)
wpk/lib.blood (Blood), rs/ (Rust), cpp/ (C++, harness, border and Qt checks), build.sh, run.sh,
timing.txt, memory.txt. Build: `BLOOD=<release folder> ./build.sh && ./run.sh`.
Repository and Blood clone were not changed.
