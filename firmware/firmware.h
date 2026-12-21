// Making the programs of a project with assemblers and compilers. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Kept apart from the simulator and the design library: only this starts other programs.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "build.h"

namespace theseus {

struct Tool {
    const char *name, *what;
    const char *command; // as for Build::command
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
