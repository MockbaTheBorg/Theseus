// Programs of a project: sources that become the images of its chips. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace theseus {

struct Build {
    std::string source, output; // relative to the project
    std::string tool;           // one of tools() in firmware.h, or "command"
    std::string command;        // for "command": a shell command with {source}, {output} and {stem}
    bool operator==(const Build &) const = default;
};

// Whether a file of the project is the output of a build: such files are never written by the simulation.
bool is_built(const std::vector<Build> &, const std::filesystem::path &folder, const std::filesystem::path &file);

} // namespace theseus
