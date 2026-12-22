// Making the programs of a project with assemblers and compilers. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Kept apart from the simulator and the design library: only this starts other programs.
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "build.h"

namespace theseus {

// The names of the files of a build, as a tool is given them: relative to the folder it runs in, or whole.
struct Files {
    std::string source, output, stem; // stem: the source without its extension
};

// An assembler or a compiler. Its steps are programs with their arguments, run without a shell; a step
// "=move A B" or "=copy A B" moves or copies a file.
struct Tool {
    const char *name, *what;
    std::function<std::vector<std::vector<std::string>>(const Files &)> steps;
};
const std::vector<Tool> &tools();

struct Built {
    const Build *build;
    bool ran = false, ok = true;
    std::string text; // what the tool printed
};

// Runs the tools whose outputs are missing or older than their source or a file it includes. `all` runs every one.
// Each runs in the folder of the project. Stops at the first that fails.
std::vector<Built> run_builds(const std::vector<Build> &, const std::filesystem::path &folder, bool all = false);

} // namespace theseus
