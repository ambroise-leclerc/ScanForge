# Continuous integration

`.github/workflows/ci.yml` runs, for each push and each pull request to `main`:

| Job | What it does |
| --- | --- |
| Linux, library and tests | GCC 16.1 in its official container, without the viewer |
| Linux, viewer | the same with GTK, WebKitGTK and the Vulkan headers |
| Linux, sanitizers | the tests with AddressSanitizer and UndefinedBehaviorSanitizer |
| Windows | the library and the command line with MSVC; experimental, it does not fail the run |

Compilations go through [cppmcache](https://github.com/ambroise-leclerc/cppmcache), whose statistics end each job. The results of the tests are
uploaded as JUnit XML (`test-results-*`); `test-badge.yml` reads those of the first job.

The tests of the viewer need a Vulkan 1.3 driver: without one they are skipped, and say so.
