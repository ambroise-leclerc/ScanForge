# ScanForge Copilot Instructions

## Build, test, and lint commands

- Use an out-of-source build. `cmake/PreventInSourceBuilds.cmake` aborts in-source configuration.
- The code uses C++ modules and `import std;`: CMake 4.2+, Ninja, and GCC 16.1, Clang 20+ with libc++ or MSVC 19.52. See `docs/TOOLCHAINS.md`.
- Canonical configure/build flow:
  ```bash
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
  cmake --build build
  ```
- The top-level CMake sends runtime targets to `build/bin/`, so the main binaries are `build/bin/scanforge` and `build/bin/scanforgeUnitTests`.
- Run the full test suite with either:
  ```bash
  ctest --test-dir build --output-on-failure --verbose
  ```
  or
  ```bash
  cmake --build build --target run_tests
  ```
- Run a single discovered CTest case:
  ```bash
  ctest --test-dir build -R "^Point3D construction$" --output-on-failure
  ```
- Run a single component or tag directly through Catch2:
  ```bash
  ./build/bin/scanforgeUnitTests "[LASProcessor]"
  ./build/bin/scanforgeUnitTests "PCD writing functionality"
  ```
- Clang-tidy is wired as an opt-in CMake analysis pass:
  ```bash
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DENABLE_CLANG_TIDY=ON
  cmake --build build
  ```
- Formatting uses the repository `.clang-format` file:
  ```bash
  clang-format -i src/PCDProcessor.hpp tests/UnitTests/PCDWriterTest.cpp
  ```

## High-level architecture

- `src/` builds the header-only `scanforge` interface library. Core functionality lives in headers, not `.cpp` files.
- `src/PointCloudTypes.hpp` defines the canonical in-memory model: `Point3D`, `RGB`, `PointXYZRGB`, and `PointCloud<T>`. Both file processors normalize loaded data into `PointCloudXYZRGB`.
- `src/PCDProcessor.hpp` owns PCD parsing and writing for ASCII, binary, and binary-compressed files. Compressed PCD handling flows through `scanforge::codec::LZFCodec` in `src/codec/LZFCodec.hpp`, plus the field-reordering helper inside `PCDProcessor`.
- `src/LASProcessor.hpp` owns LAS parsing and writing. It converts LAS point records into `PointCloudXYZRGB` and reconstructs LAS metadata with `LASHeader`.
- `app/main.cpp` is the orchestration layer: it detects the input format from the file extension, loads through `PCDProcessor` or `LASProcessor`, prints info/stats, optionally opens the OpenGL viewer, and saves through the matching header factory.
- The viewer code in `app/` lives under `scanforge::viewer` and depends on GLFW/OpenGL. Keep viewer concerns separate from the header-only library code in `src/`.
- Tests live in `tests/UnitTests/` and are organized by component (`PointCloudTypes`, `LZFCodec`, `PCDWriter`, `LASProcessor`, integration). Catch2 test discovery registers each test case with CTest, and tests run with the repository root as the working directory so paths like `tests/data/sample.pcd` resolve.

## Key conventions

- Keep core library changes header-only under `src/` unless the build structure is intentionally being changed.
- Use the existing namespace split consistently: `scanforge` for core types/processors, `scanforge::codec` for compression, `scanforge::tooling` for logging, and `scanforge::viewer` for the OpenGL UI.
- Processor APIs communicate failure through `Log::error(...)`, `bool` returns, and header validation (`header.isValid()` / `hasXYZ()`), while the CLI is the layer that catches exceptions.
- Preserve the canonical point-cloud model when adding format support: loaders should populate `PointCloudXYZRGB`, set `width`, `height`, and `is_dense`, and default missing color data to white.
- PCD naming differs between the CLI and the processor internals: the CLI exposes `--variant compressed`, while `PCDHeader::dataType` uses `binary_compressed`.
- When creating output files, follow the existing pattern of generating fresh metadata with `PCDProcessor::createXYZRGBHeader(...)` or `LASProcessor::createLASHeader(...)` instead of mutating loaded headers in place.
- Test additions should keep the existing Catch2 tag pattern so targeted runs stay useful: use component tags like `[LASProcessor]`, `[PCDWriter]`, `[PointCloudTypes]`, and reuse integration tags where appropriate.
- Follow `CONTRIBUTING.md` for naming and documentation: UpperCamelCase file/class names, lowerCamelCase functions and variables, Doxygen `@brief` comments, 4-space indentation, and pointer/reference symbols attached to the type.
