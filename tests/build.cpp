// Programs of a project, and images spread over several chips. SPDX-License-Identifier: AGPL-3.0-or-later
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>

#include "firmware.h"
#include "platform.h"
#include "project.h"
#include "theseus/image.h"

using namespace theseus;
namespace fs = std::filesystem;

namespace {

int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))

void write(const fs::path &f, const std::string &text) { std::ofstream(f) << text; }
// File times can be coarse: what follows must look newer.
// Long enough for a newer time of a file: on Windows file times are read to the second.
#ifdef _WIN32
void later() { std::this_thread::sleep_for(std::chrono::milliseconds(1100)); }
#else
void later() { std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
#endif

void pieces(const fs::path &dir) {
    // Bytes 00..07 at 0000h, and AA BB at 4000h.
    write(dir / "p.hex", ":080000000001020304050607DC\n:02400000AABB59\n:00000001FF\n");
    const std::string f = (dir / "p.hex").string();
    std::vector<std::uint8_t> big(0x8000, 0xff), small(0x4000, 0xff), even(8, 0xff), odd(8, 0xff);
    load_image(f, big);
    CHECK(big[3] == 3 && big[0x4001] == 0xbb);
    bool thrown = false;
    try {
        load_image(f, small); // the file is for this chip alone, and does not fit
    } catch (const std::exception &) {
        thrown = true;
    }
    CHECK(thrown);
    load_image(f, small, piece_of({{"offset", "0"}}));
    CHECK(small[7] == 7 && small[8] == 0xff);
    std::fill(small.begin(), small.end(), 0xff);
    load_image(f, small, piece_of({{"offset", "0x4000"}}));
    CHECK(small[0] == 0xaa && small[1] == 0xbb && small[2] == 0xff);
    load_image(f, even, piece_of({{"lanes", "even"}}));
    load_image(f, odd, piece_of({{"lanes", "odd"}}));
    CHECK(even[0] == 0 && even[3] == 6 && odd[0] == 1 && odd[3] == 7);
    write(dir / "p.bin", std::string("\x10\x11\x12\x13", 4));
    std::vector<std::uint8_t> two(2, 0xff);
    load_image((dir / "p.bin").string(), two, piece_of({{"offset", "2"}}));
    CHECK(two[0] == 0x12 && two[1] == 0x13);
}

// The project's own commands run in sh on Linux and in cmd on Windows.
#ifdef _WIN32
constexpr const char *kJoin = "type {source} {stem}.src > {output}", *kFail = "echo no such thing& exit /b 1",
                     *kTrue = "exit /b 0", *kSaid = "no such thing\r\n";
#else
constexpr const char *kJoin = "cat {source} {stem}.src > {output}", *kFail = "echo no such thing; false", *kTrue = "true",
                     *kSaid = "no such thing\n";
#endif

void builds(const fs::path &dir) {
    write(dir / "main.src", "include \"part.inc\"\n");
    write(dir / "part.inc", "one\n");
    const std::vector<Build> list = {{"main.src", "main.out", "command", kJoin}};
    auto run = [&] { return run_builds(list, dir).at(0); };
    Built b = run();
    CHECK(b.ran && b.ok && fs::exists(dir / "main.out"));
    CHECK(!run().ran);
    later();
    write(dir / "part.inc", "two\n"); // an included file changed
    CHECK(run().ran);
    CHECK(!run().ran);
    CHECK(run_builds(list, dir, true).at(0).ran);
    CHECK(is_built(list, dir, dir / "main.out") && !is_built(list, dir, dir / "main.src"));

    later();
    write(dir / "main.src", "again\n");
    const std::vector<Build> broken = {{"main.src", "main.out", "command", kFail}};
    b = run_builds(broken, dir).at(0);
    CHECK(b.ran && !b.ok && b.text == kSaid && !fs::exists(dir / "main.out"));
    const std::vector<Build> missing = {{"gone.src", "gone.out", "command", kTrue}};
    CHECK(!run_builds(missing, dir).at(0).ok);
    const std::vector<Build> unknown = {{"main.src", "x.out", "nonsense", ""}};
    bool thrown = false;
    try {
        run_builds(unknown, dir);
    } catch (const std::exception &) {
        thrown = true;
    }
    CHECK(thrown);
}

// Programs run without a shell: their arguments arrive as given, and their exit codes and output come back.
void programs(const fs::path &dir) {
    std::string out;
    CHECK(run_program({"theseus-no-such-program"}, dir, out) == -1 && out.find("not found on the path") != std::string::npos);
#ifdef _WIN32
    const std::vector<std::string> shell{"cmd", "/d", "/c"};
    const std::string line = "echo a b& exit /b 3";
#else
    const std::vector<std::string> shell{"sh", "-c"};
    const std::string line = "echo \"$0\"; exit 3";
#endif
    std::vector<std::string> args = shell;
    args.push_back(line);
#ifndef _WIN32
    args.push_back("a b"); // one argument with a space, as $0
#endif
    out.clear();
    CHECK(run_program(args, dir, out) == 3 && out.starts_with("a b"));
    out.clear();
    CHECK(run_shell("echo here", dir, out) == 0 && out.starts_with("here"));
    // The tools of the list take the names of the build as plain arguments.
    for (const Tool &t : tools())
        if (std::string(t.name) == "sdas8051") {
            const auto steps = t.steps({"a b.asm", "a b.hex", "a b"});
            CHECK(steps.size() == 3 && steps[0][2] == "a b.asm" && steps[1][2] == "a b" && steps[2][0] == "=move" &&
                  steps[2][1] == "a b.ihx" && steps[2][2] == "a b.hex");
        }
}

void saved(const fs::path &dir) {
    Project p;
    p.file = dir / "x.theseus";
    p.name = "x";
    p.builds = {{"a.asm", "a.hex", "gpasm", ""}, {"b.s", "b.ihx", "command", "make {output}"}};
    p.save();
    Project q;
    q.load(dir / "x.theseus");
    CHECK(q.builds == p.builds);
}

} // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() / "theseus-build-test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    pieces(dir);
    builds(dir);
    programs(dir);
    saved(dir);
    fs::remove_all(dir);
    std::printf(failures ? "%d failures\n" : "build ok\n", failures);
    return failures != 0;
}
