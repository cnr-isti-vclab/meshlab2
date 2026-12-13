# Vendored: hhoppe/Mesh-processing-library

Source: <https://github.com/hhoppe/Mesh-processing-library>, commit `1d72156` (2026-12-10), fetched
2026-12-12. Licence: MIT, `upstream/LICENSE` (Copyright (c) Microsoft Corporation).

The plan this serves, with its stages and decisions: [Hoppe's Mesh Processing
Library](../../docs/design/proposals/hoppe_port.md).

## Vendored files

- `LICENSE`.
- `libHh/*.h`: every header (they include each other freely).
- `libHh/*.cpp`: the geometry part only (37 files, listed in `CMakeLists.txt`). Left out: `Audio*`,
  `Image*` and `Video*` (libpng, libjpeg, ffmpeg) and `precompiled_libHh.cpp`. `Hh_main.cpp`,
  despite its name, holds platform helpers (clock, host name) and no `main`, and is needed.
- `progs/Recon/Recon.cpp`, `progs/MeshReorder/MeshReorder.cpp`, `progs/Meshfit/Meshfit.cpp` (stage 2).

Not vendored: the other programs, the window libraries (`libHwWindows`, `libHwX`), demos, tests
and build files. Later stages add the program files they need.

## Local changes

Each is marked `MeshLab:` in the code, and each is off unless the plugin's compile definitions
(`CMakeLists.txt`) turn it on, so the files still build the original programs.

1. **Assertions throw** (`libHh/Hh.h`, `libHh/Hh.cpp`, under `HH_THROW_ON_ASSERT`). A failed
   `assertx` aborted the process, so any input the code rejects closed MeshLab. It now throws
   `std::runtime_error` with the same message, which the filter reports. `assertx_aux2`,
   `assertnever_aux` and `assert_bounds_aux` lose their `noexcept` (they keep `[[noreturn]]`).
   **Limit:** libHh declares some accessors `noexcept` on purpose, so a failure reached through
   one still ends in `std::terminate`, no worse than the abort it replaces.
2. **No process setup** (`libHh/Hh_init.cpp`, `Hh.h`, `Hh.cpp`, `Stat.cpp`, `Timer.cpp`, under
   `HH_NO_PROCESS_SETUP`). libHh's static initializer `hh_init()`, which runs in any program that
   links it, turns off stdio synchronization, unties `std::cin`, installs signal handlers and,
   on Windows, switches the standard streams and the default file mode to binary: all of it
   MeshLab's state, not the library's. It now does nothing (libHh's own `HH_NO_EXCEPTION_HOOKS`
   is also defined, for the hooks). Its diagnostics (`showdf`, `showff`) reach `std::cerr` only,
   never `std::cout`, which belongs to MeshLab (`--script` writes results there), and the
   statistic, timer and warning summaries printed at exit are hidden; both stay in
   `diagnostics_transcript()`. `show_call_stack()` no longer uses `std::stacktrace`: only the
   crash handlers, which a host does not install, call it, and with GCC 14 it would need
   `-lstdc++exp` at link time.
3. **Programs as functions** (`progs/*/*.cpp`, under `HH_NO_MAIN`). `main()` is compiled out and
   an entry function, declared in `../hoppeentries.h`, takes its place:
   `hh::recon_points`, `hh::meshfit` and `hh::reorder_for_vertex_cache`. Each resets the program's file-level
   globals to their initial values (`reset_globals()`), sets them from its arguments, runs the
   program's own steps in `main`'s order, and returns the result; a mutex serializes calls,
   since the state is global. The algorithmic functions are unchanged. `Recon` reads its points
   from arrays (`process_points()`, a copy of `process_read()` without the file), refuses points
   that all lie at x = 0 (the program then reconstructs a 2D curve), and writes the contouring
   summary nowhere instead of to `std::cout` (`g_contour_os`). `Meshfit` takes the mesh and the
   points as arguments instead of `-mfile` and `-file`, runs one of its four schedules
   (`-reconstruct`, `-simplify`, `-quicksimplify`, `-zippysimplify`), and seeds `Random::G`,
   from which its stochastic operations draw, with the caller's seed, so that a run repeats.
   Its set of candidate edges is replaced by a fresh one rather than cleared: libstdc++ keeps
   the bucket count across `clear()`, and the random draw picks a bucket, so a second run in
   the same process drew other edges than the first.

4. **Floating-point parsing without `std::from_chars`** (`libHh/Hh.cpp`,
   `number_from_chars_impl`), only where libc++ marks it unavailable
   (`_LIBCPP_AVAILABILITY_HAS_FROM_CHARS_FLOATING_POINT` is 0): Apple's libc++ has it from
   macOS 26 on, and MeshLab is built for macOS 15. There floats and doubles are read with
   `strtod_l` in the "C" locale, which, like `from_chars`, ignores the process locale (a Qt
   application takes it from the environment, so a plain `strtod` could expect a decimal
   comma); it reads a bounded copy, since the range need not end in a NUL. Integers, and
   every other platform, still use `from_chars`.

## Refreshing

1. Download the new commit, and compare its `libHh/*.cpp` list with the one above: a new source
   file may be needed by the link.
2. Copy the vendored files over these, then reapply the four changes; every one sits next to a
   `MeshLab:` comment in the old copy (`git diff` of this directory shows them).
3. Rebuild, and run `DocumentTests::hoppe*` and the third-party test.

The code is C++23; `CMakeLists.txt` asks for it on this target alone.
