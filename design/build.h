// Programs of a project: sources that become the images of its chips. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace theseus {

struct Build {
    std::string source, output; // relative to the project
    std::string tool;           // one of tools(), or "command"
    std::string command;        // for "command": a shell command with {source}, {output} and {stem}
    bool operator==(const Build &) const = default;
};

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

// Whether a file of the project is the output of a build: such files are never written by the simulation.
bool is_built(const std::vector<Build> &, const std::filesystem::path &folder, const std::filesystem::path &file);

} // namespace theseus
