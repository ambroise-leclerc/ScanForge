# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

ScanForge reads, converts, streams and shows point clouds. It is written in C++23 with modules (`import std;`, `import scanforge;`):

- **the library** (`src/`, module `scanforge`): LAS, LAZ, COPC, EPT, 3D Tiles, Potree 2, PCD, PLY, E57, text; an in-memory octree and its writers;
- **the command line** (`app/`): information, statistics, conversion;
- **the viewer** (`viewer/`, module `scanforge.viewer`): a Vulkan compute engine under a WebFront 1.6 page, opened when no
  output nor question is given.

## Build and test

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release    # CMake 4.2, Ninja and GCC 16.1: needed by `import std;` (docs/TOOLCHAINS.md)
# Clang 20 or later with libc++ works too: -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_CXX_FLAGS=-stdlib=libc++ (on macOS, the clang++ of Homebrew alone)
cmake --build build
ctest --test-dir build --output-on-failure                 # run from anywhere; the tests run at the root of the project
build/bin/scanforgeUnitTests "The viewer draws*"           # one test
```

- `-DSCANFORGE_BUILD_VIEWER=OFF` builds the library, the command line and their tests without GTK, Vulkan nor WebFront.
- `cmake/Cache.cmake` compiles through cppmcache (the one installed, else a pinned release that it downloads and checks). `cppmcache -s` tells why
  something was not cached. ccache does not cache modules.
- `-DWARNINGS_AS_ERRORS=OFF -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined"` for the sanitizers. Warnings are errors otherwise.
- `-DCPM_WebFront_SOURCE=/path/to/WebFront` uses a local checkout. `SCANFORGE_WEBFRONT_TAG` pins the version.

Supported compilers and platforms: docs/TOOLCHAINS.md. What the modules ask of CMake and of a consumer: docs/MODULES.md.

## Architecture

```
src/core      :log :types :geometry :points :json
src/io        :bytes (files, HTTP through libcurl loaded at run time, disk cache) :compression (zstd, brotli)
src/formats   :las (LAS/LAZ codec) :pcd :lasprocessor :lzf; Flat.cpp (PLY, text, E57), Writers.cpp (COPC, EPT, 3D Tiles, PLY)
src/sources   :source (NodeSource, openSource) :octree; Copc, Ept, Tiles3D, Potree, Open (composition, IGN LiDAR HD)
viewer/src    :camera :scene (streaming, levels of detail) :engine (Vulkan) :catalogue; Backend.cpp links them; Ortho.cpp colours from photographs
viewer/src/Host.cpp   the window and the bridge: the ONLY unit that includes WebFront; DeskGtk.hpp, DeskCocoa.hpp and DeskWin32.hpp its systems,
                      Cocoa.mm the only Objective-C++ (AppKit, the copy of a frame into the Metal layer)
viewer/ui     the page, in TypeScript and React; viewer/generated/ScanForgeUI.hpp is written by `wf embed ScanForgeUI`
viewer/shaders        compute shaders, included as SPIR-V words; frame.glsl and Engine.cpp describe the same structures
```

Rules that are easy to break:

- **`Host.cpp` is compiled without modules** (`CXX_SCAN_FOR_MODULES OFF`): GCC 16 crashes on WebFront's senders with `-fmodules`. It sees the engine only
  through `Backend.hpp`, ordinary C++ that both sides include. `Backend::create` is defined in `Create.cpp`, which belongs to no module.
- **A change of `viewer/ui/` needs `wf check` and `wf embed ScanForgeUI`**, and the generated header is committed.
- The fields of `Telemetry` and of the structures of `Host.cpp` are read by position in `viewer/ui/bridge.ts`.
- `FrameData` (Engine.cpp) and `Frame` (frame.glsl) must match byte for byte (scalar layout).
- Data come from the network: every reader checks its bounds and returns `std::expected`; add a damaged file to `FormatsTest.cpp` for a new one.
- The shaders run on Metal through MoltenVK: no 64-bit atomics, no 64-bit integers. `tests/window.txt` is what CI plays in the macOS window.
- One thread draws and owns the scene; everything else posts to it (`ViewerBackend::post`).

Errors are returned (`io::Result<T>`, that is `std::expected<T, std::string>`), not thrown, in the library; `PCDProcessor` and `LASProcessor`, which
are older, log them and return `false`. Names: `UpperCamelCase` types, `lowerCamelCase`
functions and variables (CONTRIBUTING.md).
