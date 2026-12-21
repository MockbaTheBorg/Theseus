// SPDX-License-Identifier: AGPL-3.0-or-later
#include "build.h"

namespace theseus {

namespace fs = std::filesystem;

bool is_built(const std::vector<Build> &builds, const fs::path &folder, const fs::path &file) {
    std::error_code e;
    for (const Build &b : builds)
        if (fs::equivalent(folder / b.output, file, e))
            return true;
    return false;
}

} // namespace theseus
