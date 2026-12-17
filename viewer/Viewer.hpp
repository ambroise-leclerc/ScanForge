#pragma once
#include <string>

namespace scanforge::viewer {

struct Options {
    std::string input;                ///< What to open first; empty: the gallery.
    std::string size{"1600x1000"};
    int budgetMillions{0};            ///< Points drawn at most; 0: what the card can do.
    std::string script, recordDirectory;
};

/// Opens the window and returns when it is closed: the status of the program.
int run(const Options& options);

}  // namespace scanforge::viewer
