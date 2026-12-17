#pragma once
// The interface, as `wf embed ScanForgeUI` writes it from ui/ (README, "Working on the interface").
#include "../generated/ScanForgeUI.hpp"
#include <ViewerAssets.hpp>  // the pictures of the gallery, from assets/, embedded by CMake

namespace scanforge::viewer {
using webfront::fs::ScanForgeUI;
}  // namespace scanforge::viewer
