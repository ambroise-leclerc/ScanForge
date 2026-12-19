# Continuous integration

`.github/workflows/ci.yml` runs, for each push and each pull request to `main`:

| Job | What it does |
| --- | --- |
| Linux, library and tests | GCC 16.1 in its official container, without the viewer |
| Linux, viewer | the same with GTK, WebKitGTK and the Vulkan headers |
| Linux, sanitizers | the tests with AddressSanitizer and UndefinedBehaviorSanitizer |
| Linux, Clang 20 and 21 | Clang and libc++ of Ubuntu 26.04: the library, the command line and their tests |
| Linux, newest GCC 16 (experimental) | the newest `gcc:16` container, viewer included; its failure does not fail the run |
| macOS, viewer | Clang of Homebrew and MoltenVK: the tests, then the window itself, which plays `tests/window.txt` and uploads what it showed (`macos-window`) |
| Windows, MSVC | the library, the command line, the viewer and the tests with Visual Studio 2026 |
| Test report | what `test-badge.yml` will say of the run, from the report of the first job |

Except with the sanitizers and in the experimental job, each build is then installed and used by a project of its own (`tests/package`).

[docs/TOOLCHAINS.md](../docs/TOOLCHAINS.md) says which toolchains are supported: each has a job here.

Compilations go through [cppmcache](https://github.com/ambroise-leclerc/cppmcache), whose statistics end each job. The results of the tests are
uploaded as JUnit XML (`test-results-*`); `test-badge.yml`, run from the default branch once CI ends, sums up those of the first job.

The tests of the viewer need a Vulkan 1.3 driver: without one they are skipped, and say so.
