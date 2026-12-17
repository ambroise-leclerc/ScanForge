#include "Backend.hpp"

import scanforge.viewer;

// Backend belongs to no module: its factory is defined in a unit that belongs to none either.
namespace scanforge::viewer {

std::unique_ptr<Backend> Backend::create(std::string& why, int budgetMillions) { return makeBackend(why, budgetMillions); }

}  // namespace scanforge::viewer
