# C++ modules: decision

**Keep the modules.** ScanForge is written with named modules and `import std;`, and does not go back to headers nor offer both.

The question was opened (issue #8) when the library was header-only. The library had moved to modules (pull request #11) before this record was written: this
says what was adopted, what it costs, what was measured and what is left.

## Where the modules are

| Component | Form |
| --- | --- |
| Library (`src/`) | module `scanforge`, one partition for each `.cppm`; implementations in `.cpp` |
| Viewer engine (`viewer/src/`) | module `scanforge.viewer` |
| Command line, tests | ordinary units that `import scanforge;` |
| Window and bridge (`viewer/src/Host.cpp`) | no modules: GCC 16 stops with an internal error on WebFront's senders under `-fmodules` |
| What both sides of the bridge share (`Backend.hpp`) | an ordinary header |
| laz-perf, `Images.cpp` (stb) | third-party code, compiled without modules |

The standard library module is part of the decision: the library, the engine, the command line and the tests say `import std;`. It is what
raises the minimum versions the most.

The point types, the codecs and the PCD and LAS processors, which the issue named as candidates, all moved in the same release.

## What it takes

The minimum compilers and CMake are in [TOOLCHAINS.md](TOOLCHAINS.md). In CMake:

- a module library lists its interfaces in a `FILE_SET CXX_MODULES`;
- each target that imports sets `CXX_SCAN_FOR_MODULES` and `CXX_MODULE_STD`;
- `CMAKE_EXPERIMENTAL_CXX_IMPORT_STD` is set **before** `project()`, to a key that depends on the version of CMake (`cmake/ImportStd.cmake`):
  a new CMake release may need a new key;
- `cmake/StdModule.cmake` finds the sources of libc++'s modules where Clang does not say.

Compiler caches must know modules: [cppmcache](https://github.com/ambroise-leclerc/cppmcache) does; `ccache` does not cache them.

## Installs and packages

`cmake --install` puts the interfaces under `include/scanforge` and exports the targets with their modules; the compiler of the consumer
builds them again. A consumer needs the same settings before `project()` as ScanForge:

```cmake
cmake_minimum_required(VERSION 4.2)
# The key of CMake 4.4 and later; 4.3 and 4.2 each have their own: see ScanForge's cmake/ImportStd.cmake.
set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "f35a9ac6-8463-4d38-8eec-5d6008153e7d")
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_EXTENSIONS OFF)
project(consumer CXX)

find_package(ScanForge REQUIRED)
add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE ScanForge::scanforge)
set_target_properties(consumer PROPERTIES CXX_SCAN_FOR_MODULES ON CXX_MODULE_STD ON)
```

ScanForge keeps the key in `cmake/ImportStd.cmake`, which is not installed: a consumer writes its own. With Clang it may also need what
`cmake/StdModule.cmake` does, naming the manifest of libc++'s modules.

CI installs each supported build and uses it from a project of its own ([tests/package](../tests/package)): with GCC and Clang on Linux, on macOS
and on Windows. To do the same here:

```bash
cmake -DBUILD=build -P tests/package/Test.cmake
```

## Measurements

Apple M2 (8 cores), CMake 4.5.1, Ninja, Release, viewer off, **no compiler cache**, 2026-12-19. Three runs each; the median is given. "Clean" is
`cmake --build` after `--target clean`, tests and dependencies included; the others are a `touch` of one file, then `cmake --build`.

| Build | Clang 23.1.7 | GCC 16.2.0 |
| --- | ---: | ---: |
| Clean | 18.6 s | 42.9 s |
| After `core/Geometry.cppm` | 7.0 s | 22.3 s |
| After `sources/Source.cppm` | 6.1 s | 19.0 s |
| After `sources/Copc.cpp` | 1.2 s | 2.6 s |

The README gives what cppmcache does to these times on another machine.

What they say: an edit of an implementation is cheap; an edit of an interface that most of the library imports costs a third to a half of a clean
build.

What they do not say: **whether modules build faster than headers did.** The header-only ScanForge was a much smaller program, and no header
version of the present one exists to compare with. The decision does not rest on a gain of build time.

## Why keep them

- The code is written and passes its tests with them on the toolchains of [TOOLCHAINS.md](TOOLCHAINS.md). Going back would be a rewrite of the
  library for the benefit of older compilers only.
- A consumer writes one `import`, and sees what is exported rather than every detail of a header.
- Maintaining headers and modules side by side would double what has to be tested.

The price: recent compilers only, an experimental switch of CMake, one unit that stays outside, and a GCC pinned to 16.1 in CI.

## Follow-ups

Each can become an issue.

1. **Spare the consumer the key**: ship a CMake file to include before `project()` that sets it.
2. **Drop the experimental switch** when CMake supports `import std;` without it, and revisit the minimum CMake.
3. **Revisit the GCC pin**: the experimental job builds with the newest GCC 16. When the damaged module interfaces seen with 16.2 are understood,
   move the pin.
4. **Bring `Host.cpp` into the modules** when GCC no longer stops on WebFront's senders.
