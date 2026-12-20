<div align="center">

# ScanForge

**Open billions of LiDAR points. Stream them, look at them, convert them. In C++23.**

[![CI](https://github.com/ambroise-leclerc/ScanForge/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/ambroise-leclerc/ScanForge/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/ambroise-leclerc/ScanForge)](https://github.com/ambroise-leclerc/ScanForge/releases/latest)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![C++23 modules](https://img.shields.io/badge/C%2B%2B-23%20modules-00599C)

A point cloud **viewer**, **converter** and **library** for Linux, macOS and Windows: COPC, EPT, 3D Tiles, Potree, LAS/LAZ, E57, PLY, PCD.

[Français](docs/README.fr.md) · [See it](#see-it) · [Build](#build) · [Formats](#formats) · [How it works](#how-it-works) · [Open data](#the-open-data-of-the-gallery)

<img src="docs/media/hero.webp" width="100%" alt="The gallery over a galaxy of points; the card of the Mont-Saint-Michel is chosen, the cloud assembles itself, then its colours change in a wave from the centre">

<sub>Recorded by the program itself, in real time. 226 million points of the IGN LiDAR HD programme, coloured on the fly from its orthophotos.</sub>

</div>

```bash
scanforge                                  # the gallery
scanforge city.copc.laz                    # a file, a directory or a URL
scanforge survey.las -o survey.copc.laz    # a conversion: no window
```

## Why ScanForge

- **Nothing to download first.** A COPC, EPT, 3D Tiles or Potree URL opens as it is: the view decides what is worth reading.
- **Open data built in.** The gallery opens places surveyed by IGN LiDAR HD and USGS 3DEP, one click each.
- **A renderer written in compute shaders**, in Vulkan, that also runs on Metal through MoltenVK.
- **One program for the whole job:** look, measure, slice, get statistics, convert.
- **A library of C++23 modules:** `import scanforge;` and load your first cloud in a few lines.

Version 1.0 is built from source: see [Build](#build). The viewer is best tried on Linux; see [Limits](#limits) for what was and was not tested.

## See it

<table>
<tr>
<td width="50%"><img src="docs/media/reveal.webp" alt="San Francisco assembles itself from its centre"><br><b>13 billion points arrive.</b> San Francisco is never downloaded: the view decides which octree nodes are worth reading, from a public bucket.</td>
<td width="50%"><img src="docs/media/glass.webp" alt="The dock magnifies under the pointer and its sheets change shape"><br><b>Glass made by the engine.</b> The panels are transparent HTML. The light that bends and blurs behind them is a Vulkan pass that receives their outline at each frame.</td>
</tr>
<tr>
<td><img src="docs/media/measure.webp" alt="The height of the Eiffel tower, measured with two clicks"><br><b>Two clicks, a height.</b> The measures read the depth of the scene and stay attached to it. The gestures go from the window to the engine without asking the page, so a busy page never slows them.</td>
<td><img src="docs/media/slice.webp" alt="The Eiffel tower is cut from the ground to the top"><br><b>Cut, measure, recolour.</b> The slice, the lengths and the waves of colour are in the scene, with its depth.</td>
</tr>
</table>

| | |
| --- | --- |
| ![New York](docs/media/newyork.webp) | ![Paris](docs/media/paris.webp) |
| **New York**, 4.8 billion points, USGS | **Paris**, Notre-Dame under its scaffolding in 2023, IGN |
| ![Grand Canyon](docs/media/canyon.webp) | ![Étretat](docs/media/etretat.webp) |
| **Grand Canyon**, 22 billion points, USGS | **Étretat** in daylight, IGN |
| ![Los Angeles at dawn](docs/media/dawn.webp) | ![Classes of the Mont-Saint-Michel](docs/media/classes.webp) |
| **Los Angeles** at dawn, 217 billion points, USGS | The **classes** of a survey: each one can be hidden |
| ![The island, open](docs/media/island.webp) | ![Aiguille du Midi](docs/media/aiguille.webp) |
| What the engine is doing, **live** | **Aiguille du Midi**: the laser caught the cables |

## What the viewer does

- **Goes where you point.** Turning pivots on the point you grab, the wheel goes towards the pointer, a double-click flies there. A released gesture keeps its speed.
- **Colours what has none.** Most public surveys carry no colour. For France and the United States, ScanForge asks the open orthophotos (IGN, USGS) for the rectangle of each octree node.
- **Eight colourings**: true colour, height, relief, intensity, classes, returns, flight lines, level of detail; eight palettes.
- **Five lights, a slice, a miniature effect**, measures of lengths and heights, a guided tour, pictures without the interface.
- **Rests.** When nothing moves, the image converges over 64 frames, then the card draws nothing at all.
- Speaks English and French. `?` shortcuts are under *Views*.

| Gesture or key | |
| --- | --- |
| Drag · right drag · wheel | Turn · move · go closer |
| Double-click | Fly to a point |
| `W` `A` `S` `D` | Walk |
| `1`…`8` · `C` · `L` | Colourings · colours · light |
| `M` · `P` · `Space` | Measure · picture · tour |
| `E` · `O` · `F` · `H` | Gallery · first view · full screen · hide the interface |

## Formats

| Format | Read | Written | |
| --- | :---: | :---: | --- |
| [COPC](https://copc.io) | ● stream | ● | Files and URLs, by range requests |
| [Entwine Point Tiles](https://entwine.io/entwine-point-tile.html) | ● stream | ● | laszip, binary and zstandard tiles |
| [OGC 3D Tiles](https://www.ogc.org/standards/3dtiles/) | ● stream | ● | 1.0 `.pnts`, 1.1 glTF points, nested tilesets, ADD and REPLACE |
| [Potree 2](https://github.com/potree/PotreeConverter) | ● stream | | Brotli encoding written from the specification, not tried on a real cloud |
| LAS 1.0 to 1.4, LAZ | ● | ● | Point formats 0 to 10 in LAS; 0 to 3 and 6 to 8 in LAZ |
| PLY, E57, PCD | ● | PLY, PCD | E57 with poses, Cartesian or spherical |
| XYZ, PTS, CSV, TXT | ● | | Columns named by a header, or guessed |
| `ign:xmin,ymin,xmax,ymax` | ● stream | | The LiDAR HD tiles of a rectangle, in Lambert 93 metres, as one cloud |

A file without a hierarchy gets an octree in memory when it opens: 1.6 s for the 10.7 million points of a LAZ file, decoding included.

Not supported: Draco, meshopt and implicit tiling in 3D Tiles; meshes are ignored.

```bash
scanforge scan.e57 --info --stats
scanforge https://s3.amazonaws.com/hobu-lidar/autzen-classified.copc.laz --info
scanforge scan.laz -o tiles -f 3dtiles        # tileset.json and .pnts; 3dtiles-gltf for version 1.1
scanforge scan.laz -o scan-ept -f ept
scanforge cloud.pcd -o copy.pcd --variant compressed
```

## Build

CMake 4.2 or later and Ninja, with GCC 16.1 or Clang 20 (libc++) on Linux, the LLVM of Homebrew on macOS, or Visual Studio 2026 on Windows:
[docs/TOOLCHAINS.md](docs/TOOLCHAINS.md) lists what is supported and why. For the viewer: a Vulkan 1.3 driver with buffer device
addresses; GTK 4 and WebKitGTK 6 on Linux, macOS 13.3 and MoltenVK on a Mac, the Vulkan SDK and the WebView2 runtime on Windows.

```bash
sudo apt install ninja-build pkg-config libwebkitgtk-6.0-dev libvulkan-dev glslc
git clone https://github.com/ambroise-leclerc/ScanForge.git && cd ScanForge
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
build/bin/scanforge
```

On macOS, the Clang of Xcode has no `import std;` yet, so the compiler is the one of Homebrew:

```bash
brew install llvm cmake ninja molten-vk vulkan-headers shaderc
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER="$(brew --prefix llvm)/bin/clang++"
cmake --build build
build/bin/scanforge
```

On Windows, from a developer prompt of Visual Studio, with the Vulkan SDK installed:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl
cmake --build build
```

<img src="docs/media/macos.webp" width="640" alt="The viewer on macOS: a cloud coloured by height under the glass panel of the colourings">

<sub>macOS 26 on a runner of GitHub, whose card is virtual. The engine is the same Vulkan one, over Metal with MoltenVK.</sub>

`-DSCANFORGE_BUILD_VIEWER=OFF` builds the library and the command line alone. Nothing else has to be installed: laz-perf is compiled in; libcurl,
zstd and brotli are loaded when a cloud needs them.

### Modules, and a cache that understands them

Every unit of ScanForge is a C++ module or imports them, with `import std;`, except those at its edges: the one that includes WebFront, the macOS one in Objective-C++, the image codecs of stb and laz-perf. Compilations go through
[cppmcache](https://github.com/ambroise-leclerc/cppmcache): the one you installed, or a pinned release that CMake downloads and checks against its
SHA-256.

| Build of ScanForge, viewer included (168 units) | Without cache | With cppmcache |
| --- | ---: | ---: |
| From an empty directory, cache filled | 69 s | **11 s** |
| After a comment is edited in `Geometry.cppm`, which most of the library imports | 25 s | **6.6 s** |

<sub>Ryzen 9 3900X, GCC 16.1, 2026-12-17. Median of three for the 11 s; two runs without cache, one for each measure of the comment.</sub>

### The library

```cpp
import std;
import scanforge;

int main() {
    auto cloud = scanforge::openSource("https://s3.amazonaws.com/hobu-lidar/autzen-classified.copc.laz");
    if (!cloud) return std::println("{}", cloud.error()), 1;
    for (const auto& root : (*cloud)->roots())
        if (const auto points = (*cloud)->load(root)) std::println("{} points of {}", points->size(), (*cloud)->info().points);
}
```

`find_package(ScanForge)` once installed, or with [CPM](https://github.com/cpm-cmake/CPM.cmake):

```cmake
CPMAddPackage(NAME ScanForge GITHUB_REPOSITORY ambroise-leclerc/ScanForge GIT_TAG v1.0.0
    OPTIONS "SCANFORGE_BUILD_VIEWER OFF" "BUILD_TESTING OFF")
target_link_libraries(app PRIVATE ScanForge::scanforge)
``` A consumer also turns `import std;` on before its
`project()`: [docs/MODULES.md](docs/MODULES.md#installs-and-packages) shows how.

## How it works

```mermaid
flowchart LR
    subgraph data [Open data]
        S3[(COPC · EPT · 3D Tiles)]
        O[(Orthophotos)]
    end
    subgraph engine [Engine — C++ modules]
        W[Reading threads] --> T[Octree, levels of detail] --> V[Vulkan compute]
    end
    subgraph window [One window — WebFront 1.6]
        P[Page: React, transparent]
        G[GTK surface]
    end
    S3 --> W
    O --> W
    V -- image, no copy --> G
    G -- gestures outside the panels --> T
    P -- commands, outline of the panels --> T
    T -- telemetry at each frame --> P
```

**The page never sees a point.** [WebFront](https://github.com/BareNative/WebFront) 1.6 lends the engine a surface of the window and draws the
page over it. The engine keeps its thread, its device and its pace; its images reach the window without a copy by the processor: as DMA-BUF on
Linux, as a Metal buffer copied into the layer of the window by the card on macOS. The page publishes which regions are its own, and every other gesture goes straight to the engine.

**Points are drawn by a compute shader**, not by the fixed rasteriser, in two passes after
[Schütz, Kerbl and Wimmer](https://arxiv.org/abs/2104.07526): the nearest depth of each pixel with an atomic minimum, then the sum of every point of that
front surface with atomic additions, all on 32 bits so that Metal can run them too. The average is what keeps a city of 60 points a pixel from sparkling. Then come eye-dome lighting on two scales,
temporal accumulation, a blur pyramid, and the composition with the glass.

**The level of detail follows the time.** Nodes are read and drawn in the order of the gap between their points on the screen. In motion, the gap widens
until the frame fits; at rest, it narrows. Each point covers the distance to its neighbours, measured in each octant of its node.

| San Francisco, the view turning | Points drawn | GPU per frame | Pace |
| --- | ---: | ---: | ---: |
| Window of 1600 × 1000 | 25 million | 9.5 ms | 60 fps |
| Window of 3840 × 2160 | 25 million | 11.0 ms | 60 fps |

<sub>AMD Radeon AI PRO R9700, RADV, GNOME 50 on a virtual 60 Hz screen: 60 is the ceiling. Above 2.7 million pixels, a movement is drawn with fewer of them and
the full resolution comes back at rest, at 25 ms a frame in 4K until the image has converged.</sub>

## The open data of the gallery

| Data | Licence |
| --- | --- |
| [LiDAR HD](https://cartes.gouv.fr/telechargement/IGNF_NUAGES-DE-POINTS-LIDAR-HD) and BD ORTHO, IGN | [Licence Ouverte 2.0](https://www.etalab.gouv.fr/licence-ouverte-open-licence/), attribution to IGN |
| [3DEP](https://registry.opendata.aws/usgs-lidar/) and [The National Map](https://www.usgs.gov/programs/national-geospatial-program/national-map) imagery, USGS | Public domain |

Nothing is bundled but the small pictures of the cards. What is read is kept in `~/.cache/scanforge`, 8 GiB at most. The servers of IGN are shared by
everyone: ScanForge asks them little at a time, so a French scene takes a minute to reach its full detail the first time.

## Limits

- The window exists on Linux, macOS and Windows. On Linux it was tried with one card (AMD Radeon AI PRO R9700) and the software driver lavapipe. On macOS
  it was only ever opened by CI, on a virtual card and a screen of 1024 points at scale 1: a real Mac, a Retina screen, a trackpad and its pace
  were not tried. There the page is transparent through a key of `WKWebView` that is not public API (`drawsBackground`), which an application
  for the App Store could not use. On Windows the
  viewer is built in CI with MSVC but was never launched, and scenarios (`--script`) are not played. Windows reads local files only:
  URLs need libcurl, which is loaded on Linux and macOS.
- Touch, pen and touchpad gestures are handled but were not tried on a device.
- The interface needs a display that passes WebFront's check of the overlay; otherwise the program says why and stops.

## Working on it

[CONTRIBUTING.md](CONTRIBUTING.md) gives the conventions.

```bash
ctest --test-dir build --output-on-failure
```

The page is in [`viewer/ui`](viewer/ui), in TypeScript. `wf check` verifies it and `wf embed ScanForgeUI` writes the header that is compiled in; `wf`
comes with [WebFront's developer environment](https://github.com/BareNative/WebFront/blob/develop/docs/DEVELOPING_WITH_AGENTS.md).
[docs/CAPTURE.md](docs/CAPTURE.md) says how the pictures of this page are made.

## Contributing

Bug reports, clouds that do not open, and pull requests are welcome: [open an issue](https://github.com/ambroise-leclerc/ScanForge/issues).
[CONTRIBUTING.md](CONTRIBUTING.md) gives the conventions.

## License

[MIT](LICENSE). The work of others that ScanForge carries or builds with keeps its own licence: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
