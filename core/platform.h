// SPDX-License-Identifier: AGPL-3.0-or-later
// What differs between Linux and Windows, kept in one place.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace theseus {

// Loads a shared library and finds a symbol in it. A library named module.so is module.dll on Windows. The
// library stays loaded until the program ends. Null on failure, with the reason in error.
void *load_symbol(std::filesystem::path library, const char *symbol, std::string &error);

// The folder of the running program.
std::filesystem::path program_folder();

// Text printed in UTF-8, such as µ and −, shows as such on the console of Windows too.
void utf8_console();

// A program on the path, or empty. On Windows the name may leave out .exe.
std::filesystem::path find_program(const std::string &name);

// Runs a program in a folder, with what it prints, errors too, gathered in output. A program without a folder is
// looked for on the path. Gives its exit code, or -1 when it cannot start, with the reason in output.
int run_program(const std::vector<std::string> &args, const std::filesystem::path &folder, std::string &output);

// Runs a line of the shell, sh on Linux and cmd on Windows, in the same way.
int run_shell(const std::string &line, const std::filesystem::path &folder, std::string &output);

// The keyboard of the console in raw mode, for as long as this exists: keys come as typed, without echo, and
// Ctrl-C is a key too. Output goes out as written, with VT100 sequences understood.
class RawConsole {
  public:
    RawConsole();
    ~RawConsole();
    RawConsole(const RawConsole &) = delete;
    RawConsole &operator=(const RawConsole &) = delete;
    // Adds what has been typed to text, without waiting. False when the input has ended.
    bool read(std::string &text);

  private:
    struct Saved;
    Saved *saved_;
};

} // namespace theseus
