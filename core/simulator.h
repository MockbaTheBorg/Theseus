// Event-driven digital simulator. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "theseus/module.h"

namespace theseus {

struct Warning {
    std::string source;
    std::string code;
    std::string message;
    Time first = 0;    // when it first happened
    Time measured = 0; // worst case seen
    Time required = 0;
    std::uint64_t count = 0;
};

// A module of the core whose behaviour the simulator knows. It only describes itself: the
// simulator does the work, and is free to prepare as much of it as possible before time starts.
class Primitive {
  public:
    struct Clock {
        int pin;
        double period, high; // picoseconds; the first rising edge is after period - high
    };
    struct Gate {
        enum Kind { And, Or, Xor }; // a buffer is a one-input Xor
        struct Enable {
            int pin;
            bool active;
        };
        Kind kind;
        bool invert = false, open_collector = false;
        bool floating_high = false; // an undriven input reads as 1, otherwise as unknown
        std::vector<int> in, in_low; // those in in_low are inverted first
        int out;
        std::vector<Enable> enable; // all must be active
        Delay rise, fall, on, off;
    };
    virtual ~Primitive() = default;
    virtual std::vector<Clock> clocks() const { return {}; }
    virtual std::vector<Gate> gates() const { return {}; }
};

// Decides the level of nets that are not purely digital. It is a module too, connected to each of
// these nets: the net takes the level that this module drives, whatever the other drivers say.
class NetSolver {
  public:
    virtual void drivers_changed(int net) = 0; // one of the others drives something else now
    virtual double voltage(int net, Level) = 0;
    virtual void watch_voltage(Module &, int net, bool on) = 0;

  protected:
    ~NetSolver() = default;
};

class Simulator final : public Host {
  public:
    struct Options {
        Corner corner = Corner::Typ;
        bool strict = false;
        std::uint64_t seed = 1;
    };
    // Consecutive pins that form a bus. Only a hint: it decides which nets are stored together.
    struct PinRange {
        int first, count;
    };

    explicit Simulator(Options o) : options_(o) {}

    // ---- building, before start()
    int add_net(std::string name);
    int add_module(std::string ref, std::unique_ptr<Module> m, int pin_count, std::vector<PinRange> buses = {});
    // `listens_only`: this pin never drives the net, whatever happens.
    void connect(int module, int pin, int net, bool listens_only = false);
    // Lets the module lose and regain its supply. `remake` gives a new one, as it is after power-up;
    // chips made of gates need none.
    void set_remake(int module, std::function<std::unique_ptr<Module>()> remake) {
        modules_.at(module).remake = std::move(remake);
    }
    // The pins of a memory chip, from A0 and from D0, so that stored_byte() can find a byte in it.
    void set_memory(int module, std::vector<int> address, std::vector<int> data) {
        modules_.at(module).address = std::move(address);
        modules_.at(module).data = std::move(data);
    }
    // `module` must be a NetSolver. It is asked for every voltage.
    void set_solver(int module) { solver_module_ = module; }
    void set_solved(int net) { nets_.at(net).solved = true; }
    void start();

    // ---- running
    // The same as set_power(), for modules: it happens as soon as the present instant is over.
    void request_power(int module, bool on) { power_requests_.push_back({module, on}); }
    // Without power a chip drives nothing and forgets everything, except memories marked as
    // nonvolatile. Not to be called by modules while run_until() runs.
    void set_power(int module, bool on);
    // Runs every event up to and including `end`, or until stop() is called by a callback.
    void run_until(Time end);
    void stop() { stop_ = true; }
    // For other threads: ends run_until() soon, now and whenever it is called again.
    void interrupt() { interrupted_.store(true, std::memory_order_relaxed); }
    Time now() const { return now_; }
    std::uint64_t events() const { return events_; }
    void input(int module, std::string_view channel, std::span<const std::uint8_t> bytes);

    // ---- looking inside
    int module_count() const { return static_cast<int>(modules_.size()); }
    Module &module(int i) { return *modules_[i].impl; }
    const std::string &module_name(int i) const { return modules_[i].ref; }
    int find_module(std::string_view ref) const;
    int net_count() const { return static_cast<int>(nets_.size()); }
    int find_net(std::string_view name) const;
    const std::string &net_name(int i) const { return nets_[i].name; }
    Level net_level(int i) const { // current after run_until() returns
        return groups_[nets_[i].group].state.now.at(nets_[i].bit); }
    double net_voltage(int i) const;
    bool net_is_analog(int i) const { return nets_[i].solved; } // its voltage says more than its level
    // What a pin drives now.
    std::pair<Level, Strength> pin_drive(int module, int pin) const;
    std::vector<Warning> warnings() const;

    std::function<void(int module, std::string_view channel, std::span<const std::uint8_t>)> on_emit;
    std::function<void(int net, Level)> on_net; // every net change; leave empty for speed

    // ---- Host
    void drive(Module &, int first, int count, const Levels &, Strength, Time delay, DelayMode) override;
    void schedule(Module &, Time delay, std::uint32_t tag) override;
    void attach(Module &, int first, int count) override;
    void detach(Module &, int first, int count) override;
    void warn(Module &, const char *code, const char *message, Time measured, Time required) override;
    void emit(Module &, std::string_view channel, std::span<const std::uint8_t>) override;
    double voltage(Module &, int pin) override;
    void watch_voltage(Module &, int pin, bool on) override;
    bool is_analog(Module &, int pin) override;
    StoredByte stored_byte(Module &, int first_data_pin, bool writing) override;
    Level others(Module &, int pin, Strength &) override;

  private:
    using Word = std::uint64_t;
    static constexpr Time kNever = INT64_MAX;

    struct Net {
        std::string name;
        int group = -1, bit = 0;
        int possible_drivers = 0;
        bool solved = false; // its level comes from the solver
        Time conflict_since = -1, conflict_worst = 0, conflict_first = 0;
        Word conflicts = 0;
    };

    // Drivers store their strength in combinations that Levels does not use: z+settle is a weak
    // drive, x+settle a supply; `val` holds the level. A weak unknown does not exist.
    struct Drive : Levels {
        Drive(const Levels &l = Levels::from(Level::Z)) : Levels(l) {}
        Word differs(const Levels &o) const {
            return (val ^ o.val) | (settle ^ o.settle) | (z ^ o.z) | (x ^ o.x);
        }
        void blend(const Levels &o, Word m) {
            val ^= (val ^ o.val) & m;
            settle ^= (settle ^ o.settle) & m;
            z ^= (z ^ o.z) & m;
            x ^= (x ^ o.x) & m;
        }
    };
    struct ModuleSlot;
    struct Group;
    // A stretch of consecutive pins of a module on consecutive bits of a group. Never crosses a
    // 64-pin boundary of the module.
    struct Connection {
        ModuleSlot *module;
        Group *group;
        int pin, bit, count;
        bool drives = false, listens = false;
        Drive drive;
        std::vector<std::uint32_t> pending; // indexes into changes_, rarely more than two
    };
    struct Change { // a scheduled change of a Connection
        Time time;
        Connection *connection;
        Word mask; // bits still wanted; cancelled ones are cleared
        Levels drive;
    };
    struct Listener {
        PinWatch *watch;
        ModuleSlot *module;
        Word mask;       // of the group
        int right, left; // shifts from group bits to module pins
    };
    struct GateInput {
        Word mask; // the bits of the group that this gate reads
        int gate;
    };
    struct Group {
        NetGroup state;
        Word dirty = 0;
        Word conflict = 0;
        bool lazy = false;
        std::vector<Connection *> drivers;
        std::vector<Listener> listeners;
        std::vector<GateInput> gates;
        std::vector<int> nets; // by bit
        Connection *solver = nullptr; // of a group with one solved net
    };
    struct Gate {
        struct Input { // pins that share a group
            const Levels *net;
            Word mask, low; // the bits that are read, and those of them that count as 1 when low
        };
        Primitive::Gate::Kind kind;
        bool invert, open_collector, floating_high;
        bool dirty = false, in_wave = false;
        Level last = Level::Z; // newest level given to the output
        std::uint8_t inputs, enables;
        int first; // index into gate_inputs_, inputs before enables
        Connection *out;
        Word out_mask;
        Time rise, fall, on, off;
        int in_net, out_net; // in_net only for plain buffers and inverters, otherwise -1
        int module;
        bool unpowered;
        // Bits of one input that decide the output alone: while they stay, nothing else matters.
        const Levels *held_net = nullptr;
        Word held = 0;
    };
    // A clock source together with every buffer and inverter it drives. Their edges repeat with
    // the period of the clock, so they never enter the queue.
    struct Wave {
        struct Edge {
            Time offset; // from the start of a cycle
            Connection *connection;
            Word mask;
            bool high;
            bool quiet = false; // nobody waits for it: applied when time has passed it
        };
        struct Output {
            Connection *connection;
            Word mask;
            Time rise, fall; // both within [0, period)
            bool initial;    // level until the first edge
            bool exclusive;  // nothing else can drive this net
            bool lazy;       // nobody listens: brought up to date only when looked at
        };
        double period;
        double cycle = 0;
        Time start = 0;          // of this cycle
        std::vector<Edge> edges; // of the outputs that are not lazy, in time order
        std::size_t next = 0;
        std::vector<Output> outputs;
        Time first_edge = 0; // nothing moves before this
        bool quiet = false;  // has quiet edges
        bool direct = false; // run_short() can do its edges
        bool listen = false; // see at the next edge which edges somebody waits for

        Time next_time() const { return start + edges[next].offset; }
        void step() {
            if (++next == edges.size()) {
                next = 0;
                start = static_cast<Time>(++cycle * period);
            }
        }
    };
    struct PinMap {
        Connection *connection = nullptr;
        int offset = 0; // within the connection
    };
    struct ModuleWarning {
        const char *code;
        Warning w;
    };
    struct ModuleSlot {
        std::string ref;
        std::unique_ptr<Module> impl;
        int pin_count = 0;
        std::vector<PinRange> buses;
        std::vector<int> nets; // by pin
        std::vector<PinRef> refs;
        std::vector<PinMap> map;
        std::vector<PinWatch> watch;
        std::vector<ModuleWarning> warnings;
        bool dirty = false;
        bool on = true;
        std::function<std::unique_ptr<Module>()> remake;
        std::vector<int> address, data; // of a memory: its pins, see set_memory()
        // For others(): by pin, the other connections that may drive its net, and how many drivers its group had.
        struct Rivals {
            std::size_t seen = 0;
            std::vector<const Connection *> list;
        };
        std::vector<Rivals> rivals;
    };
    struct Event {
        Time time;
        std::uint64_t order; // equal times keep the order in which they were scheduled
        int module;          // -1 for a Change
        std::uint32_t data;  // tag, or index into changes_
    };

    // The next few events are in a sorted list, which is fastest while there are few of them.
    // The rest wait in a heap, so that large circuits do not slow it down.
    class Queue {
      public:
        Time next() const { return near_.empty() ? kNever : near_.back().time; }
        void push(Time time, int module, std::uint32_t data) {
            const Event e{time, order_++, module, data};
            if (time >= horizon_) {
                far_.push_back(e);
                std::push_heap(far_.begin(), far_.end(), later);
                return;
            }
            std::size_t i = near_.size();
            near_.push_back(e);
            for (; i > 0 && near_[i - 1].time <= time; i--)
                near_[i] = near_[i - 1];
            near_[i] = e;
            if (near_.size() > kNear)
                spill();
        }
        bool alone() const { // nothing else is due at the time of the next event
            const std::size_t n = near_.size();
            return n > 1 ? near_[n - 2].time != near_[n - 1].time : far_.empty() || far_.front().time != near_[0].time;
        }
        Event pop() {
            Event e = near_.back();
            near_.pop_back();
            if (near_.empty() && !far_.empty())
                refill();
            return e;
        }
        void forget(int module); // its events will not happen

      private:
        static constexpr std::size_t kNear = 64;
        static bool later(const Event &a, const Event &b) {
            return a.time != b.time ? a.time > b.time : a.order > b.order;
        }
        void spill();
        void refill();

        std::vector<Event> near_; // latest first, so the next event is at the back
        std::vector<Event> far_;  // all of them after those in near_
        Time horizon_ = kNever;   // events from here on go to far_
        std::uint64_t order_ = 0;
    };

    static ModuleSlot &slot_of(const Module &m) { return *static_cast<ModuleSlot *>(m.link.owner); }
    int index_of(const Module &m) const { return static_cast<int>(&slot_of(m) - modules_.data()); }
    void build_groups();
    void build_gates();
    void evaluate(Gate &);
    void build_waves();
    void arrange_wave(Wave &);
    void rebuild_waves();
    bool wave_level(const Wave &, const Wave::Output &) const; // at now_
    void cancel_pending(Connection &, Word mask);
    Time wave_time() const { return wave_queue_.empty() ? kNever : wave_queue_.front().first; }
    void queue_waves();
    Time wake_time(const Wave &w) const { return w.quiet ? next_loud_edge(w) : w.next_time(); }
    Time next_loud_edge(const Wave &) const; // the next one that somebody waits for
    void find_quiet_edges(Wave &);
    void apply_quiet_edges();
    void run_short(Time end);
    void clock_edge(Wave &);
    void take_pending(Connection &, std::uint32_t change);
    void evaluate_dirty();
    void hear_all(const Group &);
    void add_driver(Connection &);
    void run_waves();
    void update_lazy();
    void set_drive(Connection &, const Levels &, Word mask);
    void drive_connection(Connection &, const Levels &, Word mask, Time at, DelayMode);
    Word reschedule(Connection &, const Levels &, Word mask, Time at, DelayMode);
    void resolve_solved(Group &);
    void switch_supplies();
    void resolve(Group &);
    void publish(Group &, const Levels &, Word changed);
    Levels resolve_shared(Group &, Word &conflict) const;
    void track_conflicts(Group &, Word now);
    void settle();
    void call_changed();

    Options options_;
    std::vector<ModuleSlot> modules_;
    std::vector<Net> nets_;
    std::vector<Group> groups_;
    std::vector<Connection> connections_; // like groups_, fixed once start() has run
    NetGroup open_; // seen by unconnected pins
    Queue queue_;
    std::vector<Change> changes_;
    std::vector<std::uint32_t> free_changes_;
    std::vector<Time> change_times_; // NetGroup::changed_at of every group
    std::vector<Gate> gates_;
    std::vector<Gate::Input> gate_inputs_;
    std::vector<int> dirty_gates_;
    std::vector<Wave> waves_;
    std::uint64_t version_ = 0; // changes when a StoredByte may not be right any more
    bool quiet_ = false; // some wave has quiet edges
    bool tuned_ = false; // some wave has quiet edges or is direct
    std::vector<std::pair<Time, int>> wave_queue_; // heap of the next edge of each wave
    std::vector<Group *> dirty_groups_;
    std::vector<ModuleSlot *> dirty_modules_;
    std::vector<Event> due_;
    std::vector<std::pair<int, bool>> power_requests_;
    int solver_module_ = -1;
    NetSolver *solver_ = nullptr;
    Time now_ = 0;
    std::uint64_t events_ = 0;
    bool stop_ = false, started_ = false;
    std::atomic<bool> interrupted_ = false;
};

} // namespace theseus
