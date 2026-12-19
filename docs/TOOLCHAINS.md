# Toolchains and platforms

A toolchain is supported when CI builds ScanForge with it and runs the tests (`.github/workflows/ci.yml`).

| Platform | Compiler | Standard library | What CI builds |
| --- | --- | --- | --- |
| Linux x86_64 | GCC 16.1 | libstdc++ | library, command line, viewer; also with sanitizers |
| Linux x86_64 | Clang 20 and 21 | libc++ of the same version | library, command line |
| macOS 26, Apple silicon | Clang of Homebrew (`brew install llvm`), its current release | libc++ of the same | library, command line, viewer |
| Windows x86_64 | MSVC 19.52 (Visual Studio 2026) | Microsoft STL | library, command line, viewer |

## Minimum versions

| Tool | Minimum | What sets it |
| --- | --- | --- |
| CMake | 4.2 | `import std;` is experimental in CMake, behind a key that changes between releases. CI uses 4.2.3. |
| Generator | Ninja | the only one the project is built with |
| GCC | 16.1 | every unit is a module that says `import std;` |
| Clang | 20, with libc++ | libc++ 19 has no `std::jthread` and no `std::from_chars` for `double` |
| MSVC | 19.52 | the version CI builds with; older ones were never tried |

C++ modules are required today, not a plan for later: the library is the module `scanforge`, and the command line, the viewer and the tests import
it. The one exception is `viewer/src/Host.cpp`, compiled without modules.

## Not supported

- **AppleClang** (Xcode): CMake cannot scan its modules. The configuration stops and says so.
- **Clang 19 and older**: see the table above. The configuration stops.
- **GCC 15 and older**: the configuration stops. GCC 15.3 was tried: it fails on its own headers with `conflicting imported declaration` once a unit that imports `std` also includes them.
- **CMake 4.1 and older**: not tried, and refused by `cmake_minimum_required`.
- **The Makefile and Visual Studio generators**: not tried.

- The viewer is not built with Clang on Linux in CI.
- On Windows the viewer is compiled but never launched: the runner has no Vulkan driver, and the tests that draw are skipped.
- macOS on Intel is not tested.
- The images of the runners move: the versions of Homebrew's Clang and of MSVC are those they hold at the time of a run.
