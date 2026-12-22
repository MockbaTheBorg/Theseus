// SPDX-License-Identifier: AGPL-3.0-or-later
#include "platform.h"

#include <algorithm>
#include <cerrno>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>

#include <cstdio>
#include <memory>
#include <mutex>
#include <thread>
#else
#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#endif

#include <array>
#include <cstdlib>

namespace theseus {

namespace fs = std::filesystem;

void *load_symbol(fs::path library, const char *symbol, std::string &error) {
#ifdef _WIN32
    library.replace_extension(".dll");
    HMODULE h = LoadLibraryW(library.c_str());
    if (!h) {
        error = "cannot load " + library.string() + " (error " + std::to_string(GetLastError()) + ")";
        return nullptr;
    }
    void *found = reinterpret_cast<void *>(GetProcAddress(h, symbol));
#else
    void *h = dlopen(library.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        error = dlerror();
        return nullptr;
    }
    void *found = dlsym(h, symbol);
#endif
    if (!found)
        error = library.string() + " is not a Theseus module";
    return found;
}

fs::path program_folder() {
#ifdef _WIN32
    std::wstring name(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size()));
        if (n < name.size()) {
            name.resize(n);
            break;
        }
        name.resize(name.size() * 2);
    }
    return fs::path(name).parent_path();
#else
    return fs::read_symlink("/proc/self/exe").parent_path();
#endif
}

void utf8_console() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
}

fs::path find_program(const std::string &name) {
    const char *path = std::getenv("PATH");
    if (name.empty() || !path)
        return {};
#ifdef _WIN32
    const char separator = ';';
    const std::vector<std::string> endings = fs::path(name).has_extension() ? std::vector<std::string>{""}
                                                                           : std::vector<std::string>{".exe", ".com", ""};
#else
    const char separator = ':';
    const std::vector<std::string> endings{""};
#endif
    const std::string list = path;
    for (std::size_t at = 0; at <= list.size();) {
        std::size_t end = list.find(separator, at);
        if (end == std::string::npos)
            end = list.size();
        const fs::path folder = list.substr(at, end - at);
        at = end + 1;
        if (folder.empty())
            continue;
        for (const std::string &ending : endings) {
            const fs::path p = folder / (name + ending);
            std::error_code e;
            if (fs::is_regular_file(p, e))
                return p;
        }
    }
    return {};
}

namespace {

// The program itself, found on the path where it has no folder.
fs::path program_of(const std::string &name, std::string &output) {
    const fs::path p(name);
    if (p.has_parent_path()) {
        std::error_code e;
        if (fs::is_regular_file(p, e))
            return p;
        output = name + ": no such program\n";
        return {};
    }
    const fs::path found = find_program(name);
    if (found.empty())
        output = name + ": not found on the path\n";
    return found;
}

#ifdef _WIN32
std::wstring wide(const std::string &s) {
    if (s.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

// One argument as the C runtime of a Windows program takes it apart again.
std::wstring quoted(const std::wstring &a) {
    if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos)
        return a;
    std::wstring out = L"\"";
    std::size_t slashes = 0;
    for (const wchar_t c : a) {
        if (c == L'\\') {
            slashes++;
            continue;
        }
        out.append(c == L'"' ? 2 * slashes + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(2 * slashes, L'\\');
    return out + L"\"";
}

int run_line(const fs::path &program, std::wstring line, const fs::path &folder, std::string &output) {
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    HANDLE read_end = nullptr, write_end = nullptr;
    if (!CreatePipe(&read_end, &write_end, &inherit, 0)) {
        output = "cannot make a pipe\n";
        return -1;
    }
    SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);
    HANDLE nothing = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW start{};
    start.cb = sizeof start;
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdInput = nothing;
    start.hStdOutput = start.hStdError = write_end;
    PROCESS_INFORMATION process{};
    const std::wstring folder_name = folder.wstring();
    const bool started = CreateProcessW(program.empty() ? nullptr : program.c_str(), line.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, folder_name.c_str(), &start, &process);
    CloseHandle(write_end);
    if (nothing != INVALID_HANDLE_VALUE)
        CloseHandle(nothing);
    if (!started) {
        CloseHandle(read_end);
        output = "cannot start " + program.string() + " (error " + std::to_string(GetLastError()) + ")\n";
        return -1;
    }
    std::array<char, 4096> chunk;
    DWORD n = 0;
    while (ReadFile(read_end, chunk.data(), static_cast<DWORD>(chunk.size()), &n, nullptr) && n > 0)
        output.append(chunk.data(), n);
    CloseHandle(read_end);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
    return static_cast<int>(code);
}
#else
int run_argv(const fs::path &program, const std::vector<std::string> &args, const fs::path &folder, std::string &output) {
    int pipe_ends[2];
    if (pipe(pipe_ends) != 0) {
        output = "cannot make a pipe\n";
        return -1;
    }
    std::vector<char *> argv;
    for (const std::string &a : args)
        argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);
    const pid_t child = fork();
    if (child < 0) {
        close(pipe_ends[0]);
        close(pipe_ends[1]);
        output = "cannot start " + program.string() + "\n";
        return -1;
    }
    if (child == 0) {
        const int nothing = open("/dev/null", O_RDONLY);
        dup2(nothing, 0);
        dup2(pipe_ends[1], 1);
        dup2(pipe_ends[1], 2);
        close(pipe_ends[0]);
        if (chdir(folder.c_str()) != 0)
            _exit(126);
        execv(program.c_str(), argv.data());
        _exit(127);
    }
    close(pipe_ends[1]);
    std::array<char, 4096> chunk;
    for (ssize_t n; (n = ::read(pipe_ends[0], chunk.data(), chunk.size())) != 0;)
        if (n > 0)
            output.append(chunk.data(), static_cast<std::size_t>(n));
        else if (errno != EINTR)
            break;
    close(pipe_ends[0]);
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
}
#endif

} // namespace

int run_program(const std::vector<std::string> &args, const fs::path &folder, std::string &output) {
    if (args.empty()) {
        output = "no program to run\n";
        return -1;
    }
    const fs::path program = program_of(args[0], output);
    if (program.empty())
        return -1;
#ifdef _WIN32
    std::wstring line;
    for (const std::string &a : args)
        line += (line.empty() ? L"" : L" ") + quoted(wide(a));
    return run_line(program, line, folder, output);
#else
    return run_argv(program, args, folder, output);
#endif
}

int run_shell(const std::string &line, const fs::path &folder, std::string &output) {
#ifdef _WIN32
    return run_line({}, L"cmd.exe /d /s /c \"" + wide(line) + L"\"", folder, output);
#else
    return run_argv("/bin/sh", {"sh", "-c", line}, folder, output);
#endif
}

#ifdef _WIN32
struct RawConsole::Saved {
    HANDLE in, out;
    DWORD in_mode = 0, out_mode = 0;
    bool console = false;
    int translation = 0;
    // A pipe or a file is read by a thread of its own, as a pipe cannot always be asked what waits in it.
    struct Piped {
        std::mutex lock;
        std::string text;
        bool ended = false;
    };
    std::shared_ptr<Piped> piped;
};

RawConsole::RawConsole() : saved_(new Saved{GetStdHandle(STD_INPUT_HANDLE), GetStdHandle(STD_OUTPUT_HANDLE)}) {
    saved_->console = GetConsoleMode(saved_->in, &saved_->in_mode);
    if (saved_->console) {
        SetConsoleMode(saved_->in, ENABLE_VIRTUAL_TERMINAL_INPUT); // no line editing, no echo, Ctrl-C a key
    } else {
        saved_->piped = std::make_shared<Saved::Piped>();
        std::thread([piped = saved_->piped, in = saved_->in] { // left behind when the program ends
            for (;;) {
                char b[256];
                DWORD n = 0;
                const bool got = ReadFile(in, b, sizeof b, &n, nullptr) && n > 0;
                const std::lock_guard hold(piped->lock);
                if (!got) {
                    piped->ended = true;
                    return;
                }
                piped->text.append(b, n);
            }
        }).detach();
    }
    if (GetConsoleMode(saved_->out, &saved_->out_mode))
        SetConsoleMode(saved_->out, saved_->out_mode | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    std::fflush(stdout);
    saved_->translation = _setmode(_fileno(stdout), _O_BINARY); // the circuit sends its own CR LF
}

RawConsole::~RawConsole() {
    if (saved_->console)
        SetConsoleMode(saved_->in, saved_->in_mode);
    DWORD mode;
    if (GetConsoleMode(saved_->out, &mode))
        SetConsoleMode(saved_->out, saved_->out_mode);
    std::fflush(stdout);
    if (saved_->translation != -1)
        _setmode(_fileno(stdout), saved_->translation);
    delete saved_;
}

bool RawConsole::read(std::string &text) {
    if (saved_->piped) {
        const std::lock_guard hold(saved_->piped->lock);
        text += saved_->piped->text;
        saved_->piped->text.clear();
        return !saved_->piped->ended || !text.empty();
    }
    DWORD waiting = 0;
    while (GetNumberOfConsoleInputEvents(saved_->in, &waiting) && waiting > 0) {
        INPUT_RECORD r[64];
        DWORD n = 0;
        if (!ReadConsoleInputW(saved_->in, r, 64, &n))
            return false;
        for (DWORD i = 0; i < n; i++) {
            if (r[i].EventType != KEY_EVENT || !r[i].Event.KeyEvent.bKeyDown)
                continue;
            const wchar_t c = r[i].Event.KeyEvent.uChar.UnicodeChar;
            if (c == 0)
                continue;
            char u[8];
            const int k = WideCharToMultiByte(CP_UTF8, 0, &c, 1, u, sizeof u, nullptr, nullptr);
            for (WORD repeat = r[i].Event.KeyEvent.wRepeatCount; repeat > 0; repeat--)
                text.append(u, static_cast<std::size_t>(k));
        }
    }
    return true;
}
#else
struct RawConsole::Saved {
    termios mode{};
    bool tty = false;
};

RawConsole::RawConsole() : saved_(new Saved) {
    saved_->tty = tcgetattr(STDIN_FILENO, &saved_->mode) == 0;
    if (saved_->tty) {
        termios t = saved_->mode;
        cfmakeraw(&t);
        t.c_oflag = saved_->mode.c_oflag;
        tcsetattr(STDIN_FILENO, TCSANOW, &t);
    }
}

RawConsole::~RawConsole() {
    if (saved_->tty)
        tcsetattr(STDIN_FILENO, TCSANOW, &saved_->mode);
    delete saved_;
}

bool RawConsole::read(std::string &text) {
    pollfd p{STDIN_FILENO, POLLIN, 0};
    if (poll(&p, 1, 0) <= 0)
        return true;
    char b[256];
    const ssize_t n = ::read(STDIN_FILENO, b, sizeof b);
    if (n <= 0)
        return false;
    text.append(b, static_cast<std::size_t>(n));
    return true;
}
#endif

} // namespace theseus
