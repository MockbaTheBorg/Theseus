// A pin-level Z80 with ideal memory and ports. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <functional>
#include <random>
#include <string>
#include <vector>

#include "circuit.h"

struct Out {
    std::uint8_t port, value;
    bool operator==(const Out &) const = default;
};

class Z80Rig {
  public:
    // 64K of RAM and 256 ports, with no delays.
    class Memory : public theseus::Module {
      public:
        enum { A = 0, D = 16, MREQ = 24, IORQ, RD, WR, M1, COUNT };
        struct Patch {
            std::uint16_t address;
            std::uint8_t value;
        };
        std::uint8_t mem[65536] = {};
        std::vector<std::uint16_t> writes;
        std::vector<Patch> patches; // applied when the opcode at patch_pc is fetched
        std::uint16_t patch_pc = 0;
        std::vector<Out> out;
        std::function<std::uint8_t(std::uint8_t)> port;
        bool log_writes = true;
        struct Edge { // the control lines changed: what the bus showed then
            theseus::Time at;
            std::uint8_t lines; // MREQ IORQ RD WR M1, from bit 0
            std::uint16_t address;
            std::uint8_t data;
            bool operator==(const Edge &) const = default;
        };
        std::vector<Edge> *trace = nullptr;
        std::uint8_t vector = 0xff; // given when an interrupt is acknowledged

        void start() override { sensitive(MREQ, 4, theseus::Edge::Both); }
        void on_change() override {
            if (trace) {
                std::uint8_t lines = 0;
                for (int i = 0; i < 5; i++)
                    lines |= bit(MREQ + i) << i;
                trace->push_back({now(), lines, static_cast<std::uint16_t>(bus(A, 16)), static_cast<std::uint8_t>(bus(D, 8))});
            }
            bool m = !bit(MREQ), io = !bit(IORQ), rd = !bit(RD), wr = !bit(WR);
            if (io && !bit(M1)) { // interrupt acknowledge
                drive_bus(D, 8, vector, 0);
                driving_ = true;
            } else if ((m || io) && rd) {
                auto a = static_cast<std::uint16_t>(bus(A, 16));
                if (m && !bit(M1) && a == patch_pc) {
                    for (const Patch &p : patches)
                        mem[p.address] = p.value;
                    patches.clear();
                }
                drive_bus(D, 8, m ? mem[a] : port(a & 0xff), 0);
                driving_ = true;
            } else if (driving_) {
                fill_bus(D, 8, theseus::Level::Z, 0);
                driving_ = false;
            }
            bool write = wr && (m || io);
            if (write && !writing_) {
                auto a = static_cast<std::uint16_t>(bus(A, 16));
                auto v = static_cast<std::uint8_t>(bus(D, 8));
                if (!m) {
                    out.push_back({static_cast<std::uint8_t>(a), v});
                } else {
                    mem[a] = v;
                    if (log_writes)
                        writes.push_back(a);
                }
            }
            writing_ = write;
        }

      private:
        bool driving_ = false, writing_ = false;
    };

    // INT, NMI, WAIT and BUSRQ, low now and then at times drawn from a seed.
    class Stimulus : public theseus::Module {
      public:
        // `lines` says which of them move, from bit 0.
        Stimulus(unsigned seed, unsigned lines) : rng_(seed), lines_(lines) {}
        void start() override {
            for (int i = 0; i < 4; i++) {
                drive(i, true, 0);
                if (lines_ >> i & 1)
                    schedule(next(i, true), i);
            }
        }
        void on_event(std::uint32_t line) override {
            low_[line] = !low_[line];
            drive(static_cast<int>(line), !low_[line], 0);
            schedule(next(static_cast<int>(line), !low_[line]), line);
        }

      private:
        theseus::Time next(int line, bool high) {
            // How long each line stays high and low, in nanoseconds: INT, NMI, WAIT, BUSRQ.
            static const int kHigh[4] = {20000, 150000, 3000, 40000}, kLow[4] = {4000, 300, 400, 2000};
            const int most = high ? kHigh[line] : kLow[line];
            return theseus::ns(1 + rng_() % most);
        }
        std::mt19937 rng_;
        unsigned lines_;
        bool low_[4] = {};
    };

    struct Ground : theseus::Module {
        void start() override { drive(0, theseus::Level::Low, 0, theseus::Strength::Supply); }
    };

    theseus::Simulator sim{{}};
    Memory *memory;
    theseus::CpuDebug *cpu;

    // With a seed, INT, NMI, WAIT and BUSRQ are driven by a Stimulus, those of `lines` moving; otherwise they float,
    // which is high.
    Z80Rig(const std::string &modules, std::function<std::uint8_t(std::uint8_t)> port, unsigned stimulus = 0,
           unsigned lines = 15) {
        using namespace theseus;
        lib_.scan(modules);
        const ModuleInfo &info = lib_.info("z80");
        Params p;
        for (const theseus::ParamInfo &d : info.params)
            p.values[d.name] = d.value;
        p.values["cmos"] = "false";
        int z80 = sim.add_module("CPU", lib_.create(info, p), static_cast<int>(info.pins.size()), info.buses);
        auto owned = std::make_unique<Memory>();
        memory = owned.get();
        memory->port = std::move(port);
        int ram = sim.add_module("RAM", std::move(owned), Memory::COUNT);
        Params clock, button;
        clock.values["frequency"] = "8000000";
        int clk = sim.add_module("CLK", make_primitive("clock", clock), 1);
        button_ = sim.add_module("RESET", make_primitive("button", button), 2);
        const int zero = sim.add_net("GND");
        sim.connect(button_, 1, zero, true);
        sim.connect(sim.add_module("GND", std::make_unique<Ground>(), 1), 0, zero);

        auto wire = [&](const std::string &pin, int module, int other) {
            int n = sim.add_net(pin);
            sim.connect(z80, info.find_pin(pin), n);
            sim.connect(module, other, n);
        };
        for (int i = 0; i < 16; i++)
            wire("A" + std::to_string(i), ram, Memory::A + i);
        for (int i = 0; i < 8; i++)
            wire("D" + std::to_string(i), ram, Memory::D + i);
        wire("MREQ", ram, Memory::MREQ);
        wire("IORQ", ram, Memory::IORQ);
        wire("RD", ram, Memory::RD);
        wire("WR", ram, Memory::WR);
        wire("M1", ram, Memory::M1);
        wire("CLK", clk, 0);
        wire("RESET", button_, 0);
        if (stimulus) {
            int s = sim.add_module("STIM", std::make_unique<Stimulus>(stimulus, lines), 4);
            wire("INT", s, 0);
            wire("NMI", s, 1);
            wire("WAIT", s, 2);
            wire("BUSRQ", s, 3);
        }
        cpu = sim.module(z80).debug();
        sim.start();
    }

    void reset() {
        const std::uint8_t down = 1, up = 0;
        sim.input(button_, "press", {&down, 1});
        sim.run_until(sim.now() + 10 * theseus::kUs);
        sim.input(button_, "press", {&up, 1});
    }

    // Runs to the next opcode fetch, when the registers of the previous instruction are final.
    bool step() {
        std::uint64_t n = cpu->instructions();
        theseus::Time limit = sim.now() + 100 * theseus::kUs;
        while (cpu->instructions() == n && sim.now() < limit)
            sim.run_until(sim.now() + 62'500);
        return cpu->instructions() != n;
    }

  private:
    theseus::Library lib_;
    int button_;
};
