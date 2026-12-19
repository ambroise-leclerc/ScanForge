# Toolchains and platforms

A toolchain is supported when CI builds ScanForge with it and runs the tests (`.github/workflows/ci.yml`).

| Platform | Compiler | Standard library | What CI builds |
| --- | --- | --- | --- |
| Linux x86_64 | GCC 16.1 | libstdc++ | library, command line, viewer; also with sanitizers |
| Linux x86_64 | Clang 20 and 21 | libc++ of the same version | library, command line |
| macOS 26, Apple silicon | Clang of Homebrew (`brew install llvm`), its current release | libc++ of the same | library, command line, viewer |
| Windows x86_64 | MSVC 19.52 (Visual Studio 2026) | Microsoft STL | library, command line, viewer |

CI uses CMake 4.2.3 and Ninja.

- The viewer is not built with Clang on Linux in CI.
- On Windows the viewer is compiled but never launched: the runner has no Vulkan driver, and the tests that draw are skipped.
- macOS on Intel is not tested.
- The images of the runners move: the versions of Homebrew's Clang and of MSVC are those they hold at the time of a run.
