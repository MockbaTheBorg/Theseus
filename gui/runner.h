// Runs a circuit in its own thread. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "build.h"
#include "circuit.h"

// No Qt here: the window asks for news a few times per second, which costs the simulation nothing.
class Runner {
  public:
    struct Options {
        theseus::Simulator::Options simulator;
        double speed = 1; // limit, as a multiple of real time; 0: as fast as possible
        std::vector<theseus::Build> builds; // their outputs come from sources, so the simulation never writes them
    };
    ~Runner() { stop(); }

    // Throws if the circuit cannot be built. Returns the wiring problems found.
    std::vector<theseus::Warning> start(theseus::Json circuit, const std::filesystem::path &folder,
                                        const theseus::Library &, Options);
    // Ends the run. Chips that keep their contents write them to their files.
    void stop();
    bool active() const { return thread_.joinable(); }

    void set_paused(bool);
    bool paused() const { return paused_; }
    void set_speed(double limit);
    void input(const std::string &component, const std::string &channel, const std::string &bytes);
    // Takes the disk out of a drive, after writing it to its file, and puts in the one of this file, if any.
    void change_media(const std::string &component, const std::filesystem::path &file);

    // Debugging. A chip that stops pauses the whole circuit, and News::halted names it.
    std::vector<std::string> cpus() const; // the chips that can be debugged
    // To be looked at only while paused: the thread of the simulation does not touch it then.
    const theseus::CpuDebug *cpu(const std::string &ref) const;
    bool still() const { return active() && paused_ && waiting_; } // the thread waits, so the circuit can be looked at
    // Every memory of the circuit, as "chip: name". Only while still().
    std::vector<std::pair<std::string, theseus::MemoryView>> memories() const;
    void set_breakpoints(const std::string &ref, std::vector<std::uint64_t>);
    void set_watchpoints(const std::string &ref, std::vector<theseus::Watchpoint>);
    std::vector<std::string> spaces(const std::string &ref) const; // that watchpoints can watch; at any time
    // Goes on until the next instruction of this chip (step), until it reaches `until`, or until a breakpoint.
    void resume(const std::string &ref, bool step, std::optional<std::uint64_t> until = {});

    struct News {
        std::map<std::string, std::string> sound; // samples of the loudspeakers since the last call
        theseus::Time now = 0;
        double speed = 0; // of the last moments, as a multiple of real time
        std::map<std::string, std::string> output;         // terminal bytes since the last call, by component
        std::map<std::string, std::string> latest;         // the last message of each instrument since then
        std::vector<theseus::Warning> warnings;
        std::optional<std::string> error;                  // the run has ended because of it
        std::map<std::string, theseus::Level> levels;      // by net, if asked for
        std::string halted;                                // the chip that stopped the run since the last call
    };
    News take_news(bool levels);

  private:
    struct Input {
        int module;
        std::string channel, bytes;
    };
    struct Keeper { // a chip whose contents outlive the run
        int module;
        std::filesystem::path file;
    };
    void run();
    void keep_contents();
    void keep(const Keeper &);
    struct Cpu {
        int module;
        theseus::CpuDebug *debug;
        std::vector<std::uint64_t> breakpoints; // those of the user; a step adds its own for a while
        std::vector<theseus::Watchpoint> watchpoints{};
    };
    void after_halt(); // in the thread of the simulation
    std::map<std::string, Cpu> cpus_;           // fixed during a run
    std::atomic<int> halted_ = -1;              // module

    std::unique_ptr<theseus::Simulator> sim_; // belongs to the thread while that runs
    std::vector<Keeper> keepers_;
    std::thread thread_;
    std::atomic<bool> quit_ = false, paused_ = false, waiting_ = false;

    std::mutex mutex_; // guards everything below
    std::condition_variable wake_;
    double limit_ = 1;
    std::deque<Input> inputs_;
    std::vector<std::function<void()>> jobs_; // for the thread of the simulation
    News news_;
    bool want_levels_ = false;
};
