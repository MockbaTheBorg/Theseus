// SPDX-License-Identifier: AGPL-3.0-or-later
#include "runner.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <map>

#include "theseus/image.h"

using namespace theseus;
using Wall = std::chrono::steady_clock;

std::vector<Warning> Runner::start(theseus::Json circuit, const std::filesystem::path &folder,
                                   const Library &lib, Options options) {
    stop();
    auto sim = std::make_unique<Simulator>(options.simulator);

    // Chips that remember get a file in the project when the user gave none.
    std::map<std::string, std::filesystem::path> files;
    for (auto &[ref, c] : circuit.at("components").items()) {
        const ModuleInfo &m = lib.info(c.at("module"));
        if (m.writes_back.empty())
            continue;
        const auto params = c.value("params", theseus::Json::object());
        std::string file = params.value(m.writes_back, m.find_param(m.writes_back)->value);
        if (file.empty() && !folder.empty()) {
            file = "memory/" + ref + ".bin";
            if (std::filesystem::exists(folder / file))
                c["params"][m.writes_back] = file;
        }
        // A piece of a larger image, or the output of a build, stays as it is.
        const bool piece = !params.value("offset", "").empty() || params.value("lanes", "all") != "all";
        if (!file.empty() && !piece && !is_built(options.builds, folder, folder / file))
            files[ref] = folder / file;
    }
    std::vector<Warning> problems = load_circuit(circuit, folder, lib, {}, *sim);
    keepers_.clear();
    for (const auto &[ref, file] : files)
        keepers_.push_back({sim->find_module(ref), file});
    sim->on_emit = [this, s = sim.get()](int module, std::string_view channel, std::span<const std::uint8_t> b) {
        const std::lock_guard lock(mutex_);
        if (channel == "sound") {
            std::string &all = news_.sound[s->module_name(module)];
            if (all.size() < 1 << 20)
                all.append(b.begin(), b.end());
            return;
        }
        if (channel != "tty") {
            news_.latest[s->module_name(module)].assign(b.begin(), b.end());
            return;
        }
        std::string &out = news_.output[s->module_name(module)];
        if (out.size() < 1 << 20) // nobody reads a megabyte between two looks
            out.append(b.begin(), b.end());
    };
    sim->start();

    cpus_.clear();
    halted_ = -1;
    for (int m = 0; m < sim->module_count(); m++)
        if (CpuDebug *d = sim->module(m).debug()) {
            d->halt = [this, m, s = sim.get()] {
                halted_ = m;
                s->stop();
            };
            cpus_[sim->module_name(m)] = {m, d, {}};
        }

    sim_ = std::move(sim);
    news_ = {};
    inputs_.clear();
    limit_ = options.speed;
    quit_ = false;
    paused_ = false;
    thread_ = std::thread(&Runner::run, this);
    return problems;
}

void Runner::stop() {
    if (!thread_.joinable())
        return;
    quit_ = true;
    if (sim_)
        sim_->interrupt();
    wake_.notify_all();
    thread_.join();
    keep_contents();
    sim_.reset();
}

void Runner::keep_contents() {
    for (const Keeper &k : keepers_)
        keep(k);
}

void Runner::keep(const Keeper &k) {
    const auto memories = sim_->module(k.module).memories();
    if (memories.empty())
        return;
    const auto bytes = memories[0].bytes;
    try {
        std::filesystem::create_directories(k.file.parent_path());
        bool hex = false;
        if (std::ifstream f(k.file, std::ios::binary); f) {
            hex = f.peek() == ':' && std::filesystem::file_size(k.file) != bytes.size();
            std::vector<std::uint8_t> before(bytes.size(), 0xff);
            load_image(k.file.string(), before);
            if (std::equal(bytes.begin(), bytes.end(), before.begin()))
                return;
        }
        // The old file stays until the new one is complete.
        const std::string temporary = k.file.string() + ".new";
        save_image(temporary, bytes, hex);
        std::filesystem::rename(temporary, k.file);
    } catch (const std::exception &e) {
        const std::lock_guard lock(mutex_);
        news_.error = std::string("the contents of a chip were not saved: ") + e.what();
    }
}

void Runner::set_paused(bool on) {
    paused_ = on;
    wake_.notify_all();
}

void Runner::set_speed(double limit) {
    const std::lock_guard lock(mutex_);
    limit_ = limit;
}

void Runner::input(const std::string &component, const std::string &channel, const std::string &bytes) {
    if (!active())
        return;
    const int m = sim_->find_module(component); // names do not change during a run
    if (m < 0)
        return;
    const std::lock_guard lock(mutex_);
    inputs_.push_back({m, channel, bytes});
}

void Runner::change_media(const std::string &component, const std::filesystem::path &file) {
    if (!active())
        return;
    const int m = sim_->find_module(component);
    if (m < 0)
        return;
    const std::lock_guard lock(mutex_);
    jobs_.push_back([this, m, file] {
        auto k = std::find_if(keepers_.begin(), keepers_.end(), [m](const Keeper &k) { return k.module == m; });
        if (k != keepers_.end())
            keep(*k); // the disk that comes out
        if (file.empty()) {
            sim_->input(m, "eject", {});
            return;
        }
        std::ifstream in(file, std::ios::binary);
        const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), {}};
        sim_->input(m, "insert", bytes);
        if (k == keepers_.end())
            keepers_.push_back({m, file});
        else
            k->file = file;
    });
}

Runner::News Runner::take_news(bool levels) {
    const std::lock_guard lock(mutex_);
    want_levels_ = levels;
    News n = news_;
    news_.output.clear();
    news_.sound.clear();
    news_.latest.clear();
    news_.error.reset();
    news_.halted.clear();
    return n;
}

std::vector<std::string> Runner::cpus() const {
    std::vector<std::string> out;
    for (const auto &[ref, c] : cpus_)
        out.push_back(ref);
    return out;
}

const CpuDebug *Runner::cpu(const std::string &ref) const {
    const auto i = cpus_.find(ref);
    return i == cpus_.end() || !still() ? nullptr : i->second.debug;
}

std::vector<std::pair<std::string, MemoryView>> Runner::memories() const {
    std::vector<std::pair<std::string, MemoryView>> out;
    if (!still())
        return out;
    for (int m = 0; m < sim_->module_count(); m++)
        for (const MemoryView &v : sim_->module(m).memories())
            out.emplace_back(sim_->module_name(m) + ": " + v.name, v);
    return out;
}

// Changes reach the chip in the thread of the simulation, before its next slice.
void Runner::set_breakpoints(const std::string &ref, std::vector<std::uint64_t> at) {
    const std::lock_guard lock(mutex_);
    const auto i = cpus_.find(ref);
    if (i == cpus_.end())
        return;
    i->second.breakpoints = at;
    jobs_.push_back([d = i->second.debug, at] {
        d->breakpoints = at;
        d->watch(!at.empty() || !d->watchpoints.empty() || d->stop_after != ~std::uint64_t(0));
    });
}

void Runner::set_watchpoints(const std::string &ref, std::vector<Watchpoint> w) {
    const std::lock_guard lock(mutex_);
    const auto i = cpus_.find(ref);
    if (i == cpus_.end())
        return;
    i->second.watchpoints = w;
    jobs_.push_back([d = i->second.debug, w] {
        d->watchpoints = w;
        d->watch(!w.empty() || !d->breakpoints.empty() || d->stop_after != ~std::uint64_t(0));
    });
}

std::vector<std::string> Runner::spaces(const std::string &ref) const {
    const auto i = cpus_.find(ref);
    return i == cpus_.end() ? std::vector<std::string>{} : i->second.debug->spaces();
}

void Runner::resume(const std::string &ref, bool step, std::optional<std::uint64_t> until) {
    {
        const std::lock_guard lock(mutex_);
        const auto i = cpus_.find(ref);
        if (i == cpus_.end())
            return;
        jobs_.push_back([d = i->second.debug, step, until] {
            if (step)
                d->stop_after = d->instructions() + 1;
            if (until)
                d->breakpoints.push_back(*until);
            d->watch(true);
        });
    }
    set_paused(false);
}

void Runner::after_halt() {
    for (auto &[ref, c] : cpus_) { // what a step added goes again
        c.debug->stop_after = ~std::uint64_t(0);
        c.debug->breakpoints = c.breakpoints;
        c.debug->watch(!c.breakpoints.empty() || !c.watchpoints.empty());
    }
    const std::lock_guard lock(mutex_);
    news_.halted = sim_->module_name(halted_);
    news_.now = sim_->now();
    halted_ = -1;
    paused_ = true;
}

void Runner::run() {
    Time slice = 100 * kUs;
    // Where simulated and real time were last equal, for keeping pace.
    auto pace_wall = Wall::now(), mark_wall = pace_wall;
    Time pace_sim = 0, mark_sim = 0;
    try {
        while (!quit_) {
            double limit;
            std::deque<Input> inputs;
            std::vector<std::function<void()>> jobs;
            {
                std::unique_lock lock(mutex_);
                if (paused_) {
                    news_.speed = 0;
                    waiting_ = true;
                    wake_.wait(lock, [this] { return quit_ || !paused_; });
                    waiting_ = false;
                    pace_wall = mark_wall = Wall::now();
                    pace_sim = mark_sim = sim_->now();
                    continue;
                }
                limit = limit_;
                inputs.swap(inputs_);
                jobs.swap(jobs_);
            }
            for (const auto &job : jobs)
                job();
            for (const Input &i : inputs)
                sim_->input(i.module, i.channel,
                            {reinterpret_cast<const std::uint8_t *>(i.bytes.data()), i.bytes.size()});

            const auto before = Wall::now();
            sim_->run_until(sim_->now() + slice);
            auto after = Wall::now();
            if (halted_ >= 0) {
                after_halt();
                continue;
            }

            // Slices of a few milliseconds keep buttons and keys quick without costing speed.
            const auto took = after - before;
            if (took < std::chrono::milliseconds(2))
                slice = std::min<Time>(slice * 2, 5 * kMs);
            else if (took > std::chrono::milliseconds(8))
                slice = std::max<Time>(slice / 2, kUs);

            if (limit > 0) {
                const auto due = pace_wall + std::chrono::nanoseconds(static_cast<std::int64_t>(
                                                 static_cast<double>(sim_->now() - pace_sim) / 1000 / limit));
                if (due > after) {
                    std::unique_lock lock(mutex_);
                    wake_.wait_until(lock, due, [this] { return quit_ || paused_ || limit_ <= 0; });
                } else if (after - due > std::chrono::milliseconds(100)) { // too slow: do not try to catch up
                    pace_wall = after;
                    pace_sim = sim_->now();
                }
                after = Wall::now();
            } else {
                pace_wall = after;
                pace_sim = sim_->now();
            }

            const double wall = std::chrono::duration<double>(after - mark_wall).count();
            const std::lock_guard lock(mutex_);
            news_.now = sim_->now();
            if (wall >= 0.5) {
                news_.speed = static_cast<double>(sim_->now() - mark_sim) / kSec / wall;
                mark_wall = after;
                mark_sim = sim_->now();
                news_.warnings = sim_->warnings();
            }
            if (want_levels_) {
                news_.levels.clear();
                for (int i = 0; i < sim_->net_count(); i++)
                    news_.levels[sim_->net_name(i)] = sim_->net_level(i);
            }
        }
    } catch (const std::exception &e) {
        const std::lock_guard lock(mutex_);
        news_.error = e.what();
    }
}
