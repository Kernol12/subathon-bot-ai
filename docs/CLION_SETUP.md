# Open and run in CLion

## Arch Linux / KDE reference development machine

Install a C++20 compiler, Python >=3.10, CMake >=3.25 and Ninja using your normal
package manager. On Arch the base command is:

```sh
sudo pacman -S --needed base-devel cmake ninja python gtest
```

Package installation is a local owner action if the agent lacks permission. Verify the
actual installed GoogleTest version (the preset accepts >=1.17). The scaffold needs no
Qt. Product/Qt probe work requires Qt >=6.12; install the appropriate public Qt modules
and Wayland dependencies for the agreed native application. Do not assume the Arch
version alone establishes Ubuntu/package compatibility.

## CLion

1. File → Open: select this folder/root CMakeLists.txt.
2. Select your local C++ toolchain in Settings → Build, Execution, Deployment → Toolchains.
3. CLion can import CMakePresets.json. Enable `scaffold-debug` in the CMake settings
   if the imported profile is disabled. Do not enable every optional profile immediately.
4. Build/run `subathon_scaffold_info`; this identifies the scaffold, not a running server.
5. Run CTest preset commands below in CLion's terminal. CLion supports configure/build
   preset import; its test UI is additional, not a replacement for the documented commands.
6. Select a dependency-ready task in GitHub Issues/Projects, read its brief, and ask the agent
   to follow `AGENTS.md` and `docs/AGENT_WORKFLOW.md` explicitly.

```sh
cmake --preset scaffold-debug
cmake --build --preset scaffold-debug
ctest --preset scaffold-debug
```

## Acceptance tests

Use an installed GoogleTest package, or pass a source checkout path:

```sh
cmake --preset acceptance-debug -DSUBATHON_GOOGLETEST_SOURCE_DIR=/path/to/googletest
```

Alternatively explicitly permit a pinned source download (requires Git/network):

```sh
cmake --preset acceptance-debug -DSUBATHON_FETCH_GOOGLETEST=ON
cmake --build --preset acceptance-debug
ctest --preset acceptance-debug -L acceptance
```

The initial six drafts have been expanded to 19 cases for contract revision 1.
Separate review and the original run confirmed all 19 failed on FeatureNotImplemented;
see [the baseline handoff](https://github.com/Kernol12/subathon-bot-ai/blob/evidence-archive-2026-11/docs/evidence/time-credit-baseline-handoff.md).
IMPL-001 implements only the numeric credit boundary. All 19 unchanged cases and
four reviewed regression cases now pass; see [implementation evidence](https://github.com/Kernol12/subathon-bot-ai/blob/evidence-archive-2026-11/docs/evidence/impl-001-handoff.md).
Run regressions with `ctest --preset acceptance-debug -L regression`, or run the
whole preset without a label filter to include infrastructure checks too.

Named acceptance presets use the common `SUBATHON_BUILD_ACCEPTANCE_TESTS` Boolean
and `SUBATHON_ACCEPTANCE_SUITES` list, with their existing targeted dependencies.
For an older build directory containing enabled per-feature cache switches, run
`cmake --fresh --preset <name>` and reapply personal paths through user presets.
See [test strategy](TEST_STRATEGY.md) for unions and explicit `all`; the latter also
includes the host lifecycle intentional-red baselines and requires all selected SDKs.
Rate snapshots and account/session storage run ordinary acceptance.
Qt and translation CTest entries execute complete suites; GoogleTest keeps per-case
process isolation. Inspect methods/results in the native output, not a fixed CTest
node count.

## Qt / Windows

Use `qt-probe-debug` and a CMakeUserPresets.json derived from the example when Qt is
outside standard prefixes. This preset configures dependency discovery and runs
scaffold checks; actual Qt event-loop behavior is covered by `sqlite-writer-debug`.
Product minimum remains Qt 6.12; the scaffold has no GUI yet.
On Windows use MSVC 2022/x86-64 in a CLion toolchain with Ninja and Python; terminal
commands need the MSVC environment (CLion terminal/toolchain or Developer PowerShell).
`python` may replace `python3`. The historical Qt Core/Test environment probe passed
before its redundant executable was removed; that result remains recorded in
[environment evidence](https://github.com/Kernol12/subathon-bot-ai/blob/evidence-archive-2026-11/docs/evidence/coordinator-environment.md). Windows, product QML,
OBS and live-provider validation remain unperformed. Windows app distribution remains an installation-free ZIP.

## Linux development server

Copy `CMakeUserPresets.json.example` to `CMakeUserPresets.json` and fill in the Qt
6.12 and Boost ≥1.83 prefixes in `CMAKE_PREFIX_PATH` and the prepared static
libsodium 1.0.22 SDK in `SUBATHON_SODIUM_ROOT`. Qt SQL provides the SQLite driver.

```sh
cmake --preset local-dev-server
cmake --build --preset local-dev-server
```

For the network Host target `subathon_api_host_drogon`, set
`SUBATHON_DROGON_ROOT` to the independently prepared bounded HTTP successor SDK.

## Documentation sources checked during preparation

- https://www.jetbrains.com/help/clion/opening-reopening-and-closing-projects.html
- https://www.jetbrains.com/help/clion/cmake-presets.html
- https://cmake.org/cmake/help/latest/manual/cmake-presets.7.html
- https://google.github.io/googletest/quickstart-cmake.html

IDE, compiler and dependency versions should be recorded by BOOT-002 and pinned for
release only after the first relevant builds. No host-specific .idea files are bundled.

After opening the package, read docs/PROGRESS.md and open GitHub Issues/Projects for
task status. If CMake is temporarily unavailable,
`python3 tools/verify_scaffold.py` performs a limited direct GCC/Clang smoke check; this
does not replace BOOT-002 or a real GoogleTest acceptance run.


## Optional Drogon/Qt feasibility experiment

SPIKE-001 uses an explicit [local dependency setup](../tools/setup_drogon.py) and
standalone experiment CMake, separate from the root scaffold and product acceptance.
Follow [the reproduction commands](../experiments/spike-001/README.md).
No system package installation or automatic configure-time download is required on
the validated host. Use a personal CMake user preset or CMAKE_PREFIX_PATH for a local
prefix; the normal project profiles remain unchanged. Passing the bounded Linux
loopback cases does not validate the production server or Windows/Ubuntu deployment.

## Faster local builds

Local builds use two tools automatically when they work
([cmake/LocalBuildSpeed.cmake](../cmake/LocalBuildSpeed.cmake)). Hosted CI (`CI`
set) builds as before. CLion (`CLION_IDE` set) uses lld only, without ccache.

- **ccache** keeps compiled files in a shared cache, so a second work folder at
  the same commit does not compile everything again. To let work folders share
  entries, paths are made relative and the debug information names the source
  and build folders as `.` and `build`. A local test failure therefore shows its
  file as a relative path. To debug such a build, map `build` to the actual build
  folder in the debugger, or build with the option off.
- **lld** links the programs, when the selected compiler can use it.

Where the cache lives and how large it may grow is ccache's own setting. On the
owner's machine `~/.config/ccache/ccache.conf` sets
`cache_dir = /mnt/data/cache/subathon-bot-ai/ccache` and `max_size = 40G`. To use
another place, set `SUBATHON_CACHE_DIR` before configuring; the cache is then
`$SUBATHON_CACHE_DIR/ccache`, and a change needs a new configure run. Switch both
tools off for one build folder with `-DSUBATHON_LOCAL_BUILD_SPEED=OFF`; do that
when a local intended-red result differs from CI.

Measured on 6 December 2026 for the full `sqlite-reference-capture-debug` build
with the CI suite selection (32 cores): 120 s without the tools; 107 s for the
first build with them; 74 s in a fresh work folder at the same commit, with 71 %
of the files taken from the cache. Test files that embed their own folder path are
compiled again in every folder; they are the remaining time.
