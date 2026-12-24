// The controller transports against emulated firmware (firmware_emulator.hpp): whole jobs, homing, alarms, stops,
// refusals and holds on controllers that take time, wait and answer as Grbl 1.1 and Marlin do. The scripts of
// machine_selftest.cpp check single replies; these check that a job a workshop would run comes through.
//
// Nothing here opens a port: the checks of the serial link have a pseudo-terminal at its other end.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "firmware_emulator.hpp"
#include "kerfkite/errors.hpp"
#include "kerfkite/json.hpp"
#include "machine.hpp"
#include "phone_monitor.hpp"
#include "studio.hpp"

using kerfkite::Json;
using namespace kerfkite::server;

namespace {

int failures = 0, checks = 0;

#define CHECK(condition)                                                                       \
    do {                                                                                       \
        ++checks;                                                                              \
        if (!(condition)) {                                                                    \
            ++failures;                                                                        \
            std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
        }                                                                                      \
    } while (0)

void check_text(int line, const std::string &whole, const std::string &part) {
    ++checks;
    if (whole.find(part) == std::string::npos) {
        ++failures;
        std::fprintf(stderr, "%s:%d: \"%s\" does not contain \"%s\"\n", __FILE__, line, whole.c_str(), part.c_str());
    }
}
#define CHECK_TEXT(text, part) check_text(__LINE__, (text), (part))

std::string text(const Json &value) { return value.is_string() ? value.get<std::string>() : std::string(); }

template <typename F> std::string refusal(F &&call) {
    try {
        call();
    } catch (const std::exception &e) {
        return e.what();
    }
    return std::string();
}

// Virtual time that passes only while a test lets it: the transport's loop runs on its own thread, as it does in
// the server, and stops at a gate between two turns until the test wants more. Every run is the same.
class Gate {
public:
    Gate(emulated::Firmware &firmware, emulated::Clock &clock) : firmware_(firmware), clock_(clock) {}

    MachineOptions options(bool streaming) {
        MachineOptions options;
        options.open = [this](const std::string &) { return std::make_unique<emulated::EmulatedLink>(firmware_, 0.01); };
        options.ports = [] { return std::vector<PortInfo>{{"FAKE", "emulated firmware"}}; };
        options.clock = [this] { return clock_.now.load(); };
        options.wait = [this] { return turn(); };
        options.streaming = streaming;
        return options;
    }
    // Lets so many virtual seconds pass, or fewer once done() holds.
    bool until(const std::function<bool()> &done, double seconds) {
        const double end = clock_.now + seconds;
        while (clock_.now < end) {
            if (done()) return true;
            std::unique_lock<std::mutex> hold(m_);
            open_until_ = clock_.now + 0.005;
            changed_.notify_all();
            if (!changed_.wait_for(hold, std::chrono::seconds(20), [this] { return clock_.now >= open_until_ && waiting_; })) {
                std::fprintf(stderr, "the transport's loop has ended\n");
                ++failures;
                return false;
            }
        }
        return done();
    }
    void open() {
        std::lock_guard<std::mutex> hold(m_);
        over_ = true;
        changed_.notify_all();
    }
    void close() {  // for another connection: only once the loop before it has ended
        std::lock_guard<std::mutex> hold(m_);
        over_ = false;
    }
    std::function<void()> between;  // on the transport's thread, between two turns of its loop

private:
    bool turn() {
        {
            std::unique_lock<std::mutex> hold(m_);
            waiting_ = true;
            changed_.notify_all();
            changed_.wait(hold, [this] { return over_ || clock_.now < open_until_; });
            waiting_ = false;
            if (over_) return true;
        }
        firmware_.pause(0.0002);
        if (between) between();
        return false;
    }

    emulated::Firmware &firmware_;
    emulated::Clock &clock_;
    std::mutex m_;
    std::condition_variable changed_;
    double open_until_ = 0;
    bool waiting_ = false, over_ = false;
};

// A transport connected to an emulated controller.
template <typename Firmware, typename Setup> class Bench {
public:
    explicit Bench(Setup setup = Setup(), bool streaming = true) : firmware(clock, setup), gate(firmware, clock) {
        const MachineOptions options = gate.options(streaming);
        machine = std::is_same<Firmware, emulated::Marlin>::value ? marlin_machine(options) : grbl_machine(options, {"$I"});
        machine->connect("FAKE");
    }
    ~Bench() {
        gate.open();
        machine.reset();
    }
    bool until(const std::function<bool()> &done, double seconds) { return gate.until(done, seconds); }
    bool state(const char *name, double seconds = 10) {
        return until([&] { return text(status().at("state")) == name; }, seconds);
    }
    bool ready() {
        return until([&] { return status().at("ready") == Json(true); }, 10);
    }
    bool finished(double seconds) {
        return until([&] { return status().at("active") == Json(false); }, seconds);
    }
    void pass(double seconds) {
        until([] { return false; }, seconds);
    }
    void command(const char *name, Json fields = Json::object()) { machine->command(name, fields); }
    Json status() { return machine->status(); }

    emulated::Clock clock;
    Firmware firmware;
    Gate gate;
    std::unique_ptr<Machine> machine;
};
using GrblBench = Bench<emulated::Grbl, emulated::GrblSetup>;
using MarlinBench = Bench<emulated::Marlin, emulated::MarlinSetup>;

// The cable pulled out in the middle of a job. The controller has its own power: it carries out what it holds, and nobody
// has turned the spindle off.
template <typename Firmware> struct Unplugged {
    struct Cable : emulated::EmulatedLink {
        explicit Cable(Unplugged &from) : EmulatedLink(from.firmware, 0.01), from(from), out(from.out) {}
        void write(const std::string &bytes) override {
            if (dead |= out) throw std::runtime_error("write failed: Input/output error");
            EmulatedLink::write(bytes);
        }
        std::string readline(size_t limit) override {
            if (dead |= out) throw std::runtime_error("device disconnected");
            if (from.watch) from.watch(from.machine->status());
            return EmulatedLink::readline(limit);
        }
        Unplugged &from;
        std::atomic<bool> &out;
        bool dead = false;  // and stays so: the port that comes back is another
    };
    template <typename Setup> explicit Unplugged(Setup setup) : firmware(clock, setup) {
        MachineOptions options;
        options.open = [this](const std::string &) { return std::make_unique<Cable>(*this); };
        options.ports = [] { return std::vector<PortInfo>{{"FAKE", "emulated firmware"}}; };
        options.clock = [this] { return clock.now.load(); };
        options.wait = [] { return false; };
        machine = std::is_same<Firmware, emulated::Marlin>::value ? marlin_machine(options) : grbl_machine(options, {"$I"});
    }
    bool until(const std::function<bool(const Json &)> &done) {
        for (int i = 0; i < 5000 && !done(machine->status()); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return done(machine->status());
    }
    bool ready() {
        return until([](const Json &state) { return state.at("ready") == Json(true); });
    }
    // Pulls the cable once the controller holds moves, and puts it back at once.
    void pull(const std::vector<std::string> &lines) {
        machine->connect("FAKE");
        CHECK(ready());
        machine->start(lines);
        CHECK(until([&](const Json &) { return firmware.moved > 0.5; }) && firmware.spindle);
        out = true;
        CHECK(until([](const Json &state) { return state.at("connected") == Json(false); }));
        CHECK(firmware.spindle && !machine->status().at("error").is_null());
        out = false;
        machine->connect("FAKE");
    }
    emulated::Clock clock;
    Firmware firmware;
    std::atomic<bool> out{false};
    std::function<void(const Json &)> watch;  // told the state at every read; set while nothing is connected
    std::unique_ptr<Machine> machine;
};

std::string point(double x, double y) {
    char out[60];
    std::snprintf(out, sizeof out, "G1 X%.3f Y%.3f", x, y);
    return out;
}

// A circle in short moves, as an engraving, a relief or an isolation path is.
std::vector<std::string> circle(int moves, double length, int feed) {
    std::vector<std::string> lines = {"G21", "G90", "G1 F" + std::to_string(feed)};
    const double radius = 30;
    for (int i = 0; i < moves; ++i) {
        const double a = i * length / radius;
        lines.push_back(point(100 + radius * std::cos(a), 100 + radius * std::sin(a)));
    }
    lines.push_back("M5");
    return lines;
}

Json jog(const char *axis, double distance, double feed) {
    Json fields = Json::object();
    fields["axis"] = axis;
    fields["distance"] = distance;
    fields["feed"] = feed;
    return fields;
}

// The machine did exactly the lines of a job, in order.
void carried_out(const emulated::Firmware &firmware, const std::vector<std::string> &lines, size_t from = 0) {
    bool same = firmware.executed.size() == from + lines.size();
    for (size_t i = 0; same && i < lines.size(); ++i) {
        std::string bare;
        for (const char c : lines[i])
            if (c != ' ') bare += c;
        same = firmware.executed[from + i] == bare;
    }
    CHECK(same);
}

// ---- jobs -----------------------------------------------------------------------------------------------------

void long_cuts() {
    // Four sides of 80 s in all, then M5: Grbl answers M5 when the cut has ended. The moves are acknowledged long
    // before, so for most of the job nothing comes but status reports.
    const std::vector<std::string> lines = {"G21", "G90", "M3 S1000", "G4 P2", "G1 X100 F300", "G1 Y60", "G1 X0", "G1 Y0", "M5"};
    for (const bool streaming : {true, false}) {
        GrblBench b(emulated::GrblSetup(), streaming);
        CHECK(b.ready());
        b.machine->start(lines);
        CHECK(b.finished(200));
        CHECK(b.status().at("error").is_null() && b.status().at("progress") == Json(100));
        CHECK(b.firmware.resets == 0);
        CHECK(std::fabs(b.firmware.moved - 320) < 0.1);
        carried_out(b.firmware, lines);
    }
    {
        // One move of a minute and a half with nothing after it.
        GrblBench b;
        CHECK(b.ready());
        b.machine->start({"G90", "G1 X150 F100"});
        CHECK(b.finished(200));
        CHECK(b.status().at("error").is_null() && b.firmware.resets == 0);
        CHECK(std::fabs(b.firmware.at[0] - 150) < 1e-6);  // completion is not reported before the move ends
    }
    {
        // Marlin answers M400 when its planner is empty, and says it is busy meanwhile.
        MarlinBench b;
        CHECK(b.ready());
        b.machine->start({"G21", "G90", "G1 X100 F100", "G1 Y60", "G1 X0", "G1 Y0"});
        CHECK(b.finished(300));
        CHECK(b.status().at("error").is_null() && b.firmware.resets == 0);
        CHECK(std::fabs(b.firmware.moved - 320) < 0.1);
    }
    {
        // A firmware built without those messages gets time for its homing cycle and for the end of a job.
        emulated::MarlinSetup silent;
        silent.keepalive = 0;
        MarlinBench b(silent);
        CHECK(b.ready());
        b.command("home");
        CHECK(b.finished(100));
        b.machine->start({"G90", "G1 X100 F150"});
        CHECK(b.finished(100));
        CHECK(b.status().at("error").is_null() && b.firmware.resets == 0);
    }
}

void short_moves() {
    // 0.2 mm moves at 3000 mm/min pass in 4 ms, far less than a line and its answer take. With the buffer kept
    // full the planner never runs dry; one line at a time it does at nearly every move.
    const std::vector<std::string> lines = circle(1500, 0.2, 3000);
    for (const double latency : {0.001, 0.004, 0.008}) {
        emulated::GrblSetup setup;
        setup.latency = latency;
        GrblBench b(setup);
        CHECK(b.ready());
        b.machine->start(lines);
        CHECK(b.finished(60));
        CHECK(b.status().at("error").is_null());
        CHECK(b.firmware.overflow == 0 && b.firmware.lost == 0 && b.firmware.fullest < 128);
        if (latency < 0.005) CHECK(b.firmware.starved == 0);
        carried_out(b.firmware, lines);
    }
    {
        emulated::GrblSetup setup;
        setup.latency = 0.004;
        GrblBench b(setup, false);
        CHECK(b.ready());
        b.machine->start(lines);
        CHECK(b.finished(60));
        CHECK(b.firmware.starved > 1000);
        carried_out(b.firmware, lines);
    }
    for (const size_t rx : {size_t(64), size_t(255), size_t(1024)}) {
        // The size the controller reports is the size that is used.
        emulated::GrblSetup setup;
        setup.rx = rx;
        GrblBench b(setup);
        CHECK(b.ready());
        b.machine->start(circle(400, 0.2, 3000));
        CHECK(b.finished(60));
        CHECK(b.firmware.overflow == 0 && b.firmware.fullest < rx);
        CHECK(b.firmware.fullest > rx / 2 || rx > 1000);
    }
    {
        // A controller that does not report it is taken for Grbl 1.1's 128 characters.
        emulated::GrblSetup setup;
        setup.options = false;
        GrblBench b(setup);
        CHECK(b.ready());
        b.machine->start(circle(400, 0.2, 3000));
        CHECK(b.finished(60));
        CHECK(b.firmware.overflow == 0 && b.firmware.starved == 0);
    }
}

void memory_writes() {
    // Grbl does not hear its serial port while it writes a setting or a work zero: nothing may be under way then.
    std::vector<std::string> lines = {"G21", "G90"};
    for (int i = 1; i <= 20; ++i) {
        lines.push_back(point(i, 0) + " F2000");
        lines.push_back(point(i, 1));
        lines.push_back("G10 L20 P1 Z0");
        lines.push_back("$110=4000");
    }
    lines.push_back("M5");
    GrblBench b;
    CHECK(b.ready());
    b.machine->start(lines);
    CHECK(b.finished(60));
    CHECK(b.status().at("error").is_null());
    CHECK(b.firmware.lost == 0);
    carried_out(b.firmware, lines);
}

void holds() {
    const std::vector<std::string> lines = circle(1500, 0.2, 1500);
    GrblBench b;
    CHECK(b.ready());
    b.machine->start(lines);
    b.pass(2);
    b.command("hold");
    CHECK(b.state("Hold", 2));
    const double stood = b.firmware.moved;
    b.pass(60);  // longer than any acknowledgement may take
    CHECK(b.firmware.moved == stood);
    CHECK(b.status().at("active") == Json(true) && b.status().at("error").is_null());
    b.command("resume");
    CHECK(b.finished(60));
    CHECK(b.status().at("error").is_null() && b.firmware.resets == 0 && b.firmware.overflow == 0);
    carried_out(b.firmware, lines);
}

void safety_door() {
    const std::vector<std::string> lines = circle(1500, 0.2, 1500);
    GrblBench b;
    CHECK(b.ready());
    b.machine->start(lines);
    b.pass(2);
    b.firmware.open_door(true);
    CHECK(b.state("Door open", 2));
    CHECK(!refusal([&] { b.command("resume"); }).empty());
    b.pass(40);
    CHECK(b.status().at("error").is_null());
    b.firmware.open_door(false);
    CHECK(b.state("Hold", 2));  // closed: it can be resumed, and does not resume by itself
    const double stood = b.firmware.moved;
    b.pass(5);
    CHECK(b.firmware.moved == stood);
    b.command("resume");
    CHECK(b.finished(60));
    CHECK(b.status().at("error").is_null() && b.firmware.resets == 0);
    carried_out(b.firmware, lines);
}

// ---- alarms, stops and what follows ---------------------------------------------------------------------------

void homing() {
    for (const bool reports : {false, true}) {
        // A machine with homing enabled starts locked. That is not a fault, and Home is what it waits for.
        emulated::GrblSetup setup;
        setup.homing = true;
        setup.reports_homing = reports;
        setup.homing_seconds = 45;
        GrblBench b(setup);
        CHECK(b.state("Alarm"));
        CHECK(b.ready());
        CHECK(b.status().at("error").is_null() && b.status().at("recoverable") == Json(true));
        CHECK(b.status().at("position_lost") == Json(true));
        CHECK_TEXT(refusal([&] { b.machine->start({"G1 X1 F100"}); }), "locked");
        CHECK_TEXT(refusal([&] { b.command("jog", jog("X", 1, 100)); }), "locked");
        b.command("home");
        CHECK(b.state("Home", 1));
        CHECK(!refusal([&] { b.command("home"); }).empty());  // once
        b.pass(20);  // no status report comes meanwhile
        CHECK(b.status().at("active") == Json(true) && b.status().at("error").is_null());
        CHECK(b.finished(40) && b.state("Idle", 2));
        CHECK(b.firmware.resets == 0);
        CHECK(b.status().at("position_lost") == Json(false));
        b.command("jog", jog("X", 5, 600));
        CHECK(b.finished(5));
        b.machine->start({"G90", "G1 X10 F600", "M5"});
        CHECK(b.finished(10) && b.status().at("error").is_null());
        b.command("home");  // and again from Idle
        CHECK(b.finished(60) && b.status().at("error").is_null() && b.firmware.resets == 0);
    }
    {
        // Unlocked instead: usable, but where the work is has to be set.
        emulated::GrblSetup setup;
        setup.homing = true;
        GrblBench b(setup);
        CHECK(b.state("Alarm") && b.ready());
        b.command("unlock");
        CHECK(b.finished(5) && b.state("Idle", 2));
        CHECK(b.status().at("position_lost") == Json(true));
        b.command("zero");
        CHECK(b.finished(5));
        CHECK(b.status().at("position_lost") == Json(false));
    }
}

void stops() {
    GrblBench b;
    CHECK(b.ready());
    b.machine->start(circle(3000, 0.2, 1500));
    b.pass(3);
    b.command("reset");
    CHECK(b.status().at("active") == Json(false));
    const std::string reason = text(b.status().at("error"));
    CHECK_TEXT(reason, "Stopped");
    b.pass(10);
    CHECK(b.firmware.resets == 1);                       // once: its banner and alarm are not new faults
    CHECK(text(b.status().at("error")) == reason);        // and do not replace the reason
    CHECK(b.status().at("position_lost") == Json(true));  // Grbl said so: ALARM:3
    const double stood = b.firmware.moved;
    CHECK_TEXT(refusal([&] { b.machine->start({"G1 X1 F100"}); }), "Unlock or Home");
    // No reconnection is needed: the settings were read again.
    CHECK(b.status().at("recoverable") == Json(true));
    b.command("unlock");
    CHECK(b.finished(5) && b.state("Idle", 2));
    CHECK(b.status().at("error").is_null() && b.status().at("ready") == Json(true));
    CHECK(b.firmware.moved == stood);  // nothing of the stopped job was left to run
    b.machine->start({"G90", "G1 X10 F1000", "M5"});
    CHECK(b.finished(30) && b.status().at("error").is_null());
}

// A controller that answers every line at once, in real time: the transport's loop never rests.
class EagerLink : public Link {
public:
    explicit EagerLink(std::atomic<int> &resets) : resets_(resets) { replies_.push_back("Grbl 1.1h ['$' for help]\n"); }
    void write(const std::string &bytes) override {
        if (bytes == "\x18") ++resets_, replies_ = {"Grbl 1.1h ['$' for help]\n"};
        else if (bytes == "?") replies_.push_back(moving_ ? "<Run|MPos:0,0,0>\n" : "<Idle|MPos:0,0,0>\n");
        else if (bytes == "$$\n") replies_.insert(replies_.end(), {"$30=1000\n", "$32=0\n", "ok\n", "<Idle|MPos:0,0,0>\n"});
        else replies_.push_back("ok\n"), moving_ = true;
    }
    std::string readline(size_t) override {
        if (replies_.empty()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            return std::string();
        }
        std::string next = replies_.front();
        replies_.pop_front();
        return next;
    }
    void close() override {}

private:
    std::atomic<int> &resets_;
    bool moving_ = false;
    std::deque<std::string> replies_;
};

void stop_is_not_kept_waiting() {
    std::atomic<int> resets{0};
    MachineOptions options;
    options.open = [&](const std::string &) { return std::make_unique<EagerLink>(resets); };
    options.ports = [] { return std::vector<PortInfo>{{"FAKE", "answers at once"}}; };
    std::unique_ptr<Machine> machine = grbl_machine(options, {});
    machine->connect("FAKE");
    bool started = false;
    for (int i = 0; i < 600 && !started; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        started = refusal([&] { machine->start(std::vector<std::string>(2000000, "G1 X1 F100")); }).empty();
    }
    CHECK(started);
    // The worst few are allowed more: a busy computer may leave any one thread waiting. A lock that is kept makes them all slow.
    std::vector<double> waited;
    for (int i = 0; i < 200; ++i) {
        const auto asked = std::chrono::steady_clock::now();
        machine->status();
        waited.push_back(std::chrono::duration<double>(std::chrono::steady_clock::now() - asked).count());
    }
    std::sort(waited.begin(), waited.end());
    CHECK(machine->status().at("active") == Json(true));
    CHECK(waited[195] < 0.05 && waited.back() < 1);
    const auto asked = std::chrono::steady_clock::now();
    machine->command("reset", Json::object());
    CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - asked).count() < 0.2);
    CHECK(resets == 1);
    machine->disconnect();
}

void unheard_stop() {
    // Stop, sent while the controller writes a work zero and hears nothing, is sent again until it is confirmed.
    emulated::GrblSetup setup;
    setup.write_seconds = 1.5;
    GrblBench b(setup);
    CHECK(b.ready());
    b.gate.between = [&b, sent = false]() mutable {
        if (!sent && b.firmware.deaf()) sent = true, b.command("reset");
    };
    b.machine->start({"G90", "G10 L20 P1 Z0", "G1 X200 F600", "M5"});
    CHECK(b.until([&] { return b.firmware.resets == 1; }, 5));
    CHECK(b.firmware.unheard >= 1 && b.firmware.unheard <= 2);
    b.pass(10);
    CHECK(b.firmware.resets == 1);
    CHECK(b.status().at("recoverable") == Json(true));
}

void refused_lines() {
    {
        // A line of a job the controller refuses stops the job, once, and says why.
        GrblBench b;
        CHECK(b.ready());
        std::vector<std::string> lines = circle(200, 0.2, 1500);
        lines.insert(lines.begin() + 50, "G123");
        b.machine->start(lines);
        CHECK(b.finished(30));
        CHECK_TEXT(text(b.status().at("error")), "error:20 (");
        b.pass(8);
        CHECK(b.firmware.resets == 1);
        CHECK_TEXT(text(b.status().at("error")), "error:20 (");
        b.command("unlock");
        CHECK(b.finished(5) && b.status().at("error").is_null());
    }
    {
        // A jog the controller refuses moves nothing: it is reported, and nothing is reset.
        emulated::GrblSetup setup;
        setup.homing = setup.soft_limits = true;
        setup.homing_seconds = 2;
        GrblBench b(setup);
        CHECK(b.state("Alarm") && b.ready());
        b.command("home");
        CHECK(b.finished(10) && b.state("Idle", 2));
        b.command("jog", jog("X", -5, 600));
        CHECK(b.finished(5) && b.state("Idle", 2));
        CHECK_TEXT(text(b.status().at("notice")), "error:15 (the jog would leave");
        CHECK(b.status().at("notices") == Json(1));
        CHECK(b.status().at("error").is_null() && b.firmware.resets == 0);
        b.command("jog", jog("X", 5, 600));
        CHECK(b.finished(5) && std::fabs(b.firmware.at[0] - 5) < 1e-6);
        CHECK(b.status().at("notices") == Json(1));
    }
    {
        // Home on a controller without homing: a notice, and the stop it was to clear still stands.
        GrblBench b;
        CHECK(b.ready());
        b.command("reset");
        CHECK(b.until([&] { return b.status().at("recoverable") == Json(true); }, 10));
        b.command("home");
        CHECK(b.finished(5));
        CHECK_TEXT(text(b.status().at("notice")), "error:5 (homing is not enabled");
        CHECK_TEXT(text(b.status().at("error")), "Stopped");
        CHECK(b.until([&] { return b.status().at("recoverable") == Json(true); }, 10));
        b.command("unlock");
        CHECK(b.finished(5) && b.status().at("error").is_null());
    }
}

void limits() {
    {
        // A limit switch in a job: Grbl answers nothing but a reset, and is reset once.
        GrblBench b;
        CHECK(b.ready());
        b.machine->start(circle(3000, 0.2, 1500));
        b.pass(2);
        b.firmware.hit_limit_switch();
        CHECK(b.finished(5));
        CHECK_TEXT(text(b.status().at("error")), "ALARM:1 (a limit switch was hit");
        b.pass(8);
        CHECK(b.firmware.resets == 1);
        CHECK_TEXT(text(b.status().at("error")), "ALARM:1 (");
        CHECK(b.status().at("position_lost") == Json(true));
        CHECK(b.status().at("recoverable") == Json(true));
        b.command("unlock");
        CHECK(b.finished(5) && b.state("Idle", 2));
    }
    {
        // A job that would leave the travel: the position is kept.
        emulated::GrblSetup setup;
        setup.homing = setup.soft_limits = true;
        setup.homing_seconds = 2;
        GrblBench b(setup);
        CHECK(b.state("Alarm") && b.ready());
        b.command("home");
        CHECK(b.finished(10) && b.state("Idle", 2));
        b.machine->start({"G90", "G1 X400 F1000", "M5"});
        CHECK(b.finished(10));
        CHECK_TEXT(text(b.status().at("error")), "ALARM:2 (the move would leave");
        CHECK(b.status().at("position_lost") == Json(false));
    }
}

void settings_that_move_the_zero() {
    GrblBench b;
    CHECK(b.ready());
    b.command("jog", jog("X", 10, 1000));
    CHECK(b.finished(5));
    b.command("zero");
    CHECK(b.finished(5) && b.status().at("position_lost") == Json(false));
    b.pass(6);
    CHECK(std::fabs(b.status().at("work_position").at("x").get<double>()) < 1e-6);
    // What measures no distance leaves the zero where it was, and so does a value the controller has already.
    b.machine->start({"$110=4000", "$$"});
    CHECK(b.finished(5) && b.status().at("position_lost") == Json(false));
    b.machine->start({"$100=80", "$$"});
    CHECK(b.finished(5) && b.status().at("position_lost") == Json(false));
    b.machine->start({"$100=100", "$$"});
    CHECK(b.finished(5));
    b.pass(6);
    // The machine has not moved, and is no longer at zero.
    CHECK(std::fabs(b.status().at("work_position").at("x").get<double>() + 2) < 1e-3);
    CHECK(b.status().at("position_lost") == Json(true));
    b.command("zero");
    CHECK(b.finished(5) && b.status().at("position_lost") == Json(false));
    b.machine->start({"$3=1", "$$"});  // X now runs the other way
    CHECK(b.finished(5) && b.status().at("position_lost") == Json(true));
    // Each axis by itself: Z on a touch plate does not answer for X.
    b.command("zero");
    CHECK(b.finished(5));
    b.machine->start({"$100=90", "$102=410", "$$"});
    CHECK(b.finished(5));
    b.machine->start({"G10 L20 P1 Z0"});
    CHECK(b.finished(5) && b.status().at("position_lost") == Json(true));
    b.machine->start({"G10 L20 P1 X0"});
    CHECK(b.finished(5) && b.status().at("position_lost") == Json(false));
    {
        // Homing finds the machine again, not a work zero kept in millimetres of the old size.
        emulated::GrblSetup setup;
        setup.homing = true;
        setup.homing_seconds = 2;
        GrblBench h(setup);
        CHECK(h.state("Alarm") && h.ready());
        h.command("home");
        CHECK(h.finished(10) && h.state("Idle", 2));
        h.command("zero");
        CHECK(h.finished(5));
        h.machine->start({"$101=81", "$$"});
        CHECK(h.finished(5) && h.status().at("position_lost") == Json(true));
        h.command("home");
        CHECK(h.finished(10) && h.state("Idle", 2) && h.status().at("position_lost") == Json(true));
        h.command("zero");
        CHECK(h.finished(5) && h.status().at("position_lost") == Json(false));
    }
    {
        MarlinBench m;
        CHECK(m.ready());
        m.command("zero");
        CHECK(m.finished(5) && m.status().at("position_lost") == Json(false));
        m.machine->start_checked({"M203 X400", "M503"});
        CHECK(m.finished(5) && m.status().at("position_lost") == Json(false));
        m.machine->start_checked({"M92 Y81", "M503"});
        CHECK(m.finished(5) && m.status().at("position_lost") == Json(true));
        m.command("home");
        CHECK(m.finished(60) && m.status().at("position_lost") == Json(true));
        m.command("zero");
        CHECK(m.finished(5) && m.status().at("position_lost") == Json(false));
    }
}

// The same settings changed in every other way there is, and those that move the place a machine counts from once homed.
void settings_changed_elsewhere() {
    const auto lost = [](auto &bench) { return bench.status().at("position_lost") == Json(true); };
    const auto axes = [](auto &bench) { return text(bench.status().at("zero_axes")); };
    for (const bool restarts : {true, false}) {
        // The settings the firmware came with, brought back.
        emulated::GrblSetup setup;
        setup.homing = true;
        setup.homing_seconds = 2;
        setup.restarts = restarts;
        GrblBench b(setup);
        CHECK(b.state("Alarm") && b.ready());
        b.command("home");
        CHECK(b.finished(10) && b.state("Idle", 2));
        b.command("zero");
        CHECK(b.finished(5) && !lost(b));
        b.machine->start({"$RST=$"});
        CHECK(b.finished(5) && b.until([&] { return lost(b); }, 5));
        b.pass(6);
        if (restarts) CHECK_TEXT(text(b.status().at("error")), "Unexpected controller reset");
        b.command("home");  // homing is not enough
        CHECK(b.finished(10) && b.state("Idle", 5) && lost(b));
        b.command("zero");
        CHECK(b.finished(5) && !lost(b) && axes(b) == "XYZ");
    }
    {
        // Changed by another program: seen when the settings are read again.
        GrblBench b;
        CHECK(b.ready());
        b.command("zero");
        CHECK(b.finished(5));
        b.machine->start({"$$"});
        CHECK(b.finished(5) && !lost(b));
        b.firmware.written[101] = 90;
        b.machine->start({"$$"});
        CHECK(b.finished(5) && lost(b));
        b.command("zero");
        CHECK(b.finished(5) && !lost(b));
        b.machine->start({"$$"});  // the same settings again
        CHECK(b.finished(5) && !lost(b));
        const auto stopped = [&] {
            b.command("reset");
            CHECK(b.until([&] { return b.status().at("recoverable") == Json(true); }, 10));
            b.command("unlock");
            return b.finished(5) && b.state("Idle", 2);
        };
        CHECK(stopped() && !lost(b));
        b.firmware.written[3] = 2;
        CHECK(stopped() && lost(b));
        // And while this program was not connected.
        b.command("zero");
        CHECK(b.finished(5) && !lost(b));
        for (const bool changed : {false, true}) {
            b.gate.open();
            b.machine->disconnect();
            b.gate.close();
            if (changed) b.firmware.written[100] = 81;
            b.machine->connect("FAKE");
            CHECK(b.ready() && lost(b) == changed);
        }
    }
    {
        // By their names: $/axes/... of FluidNC, $X/... of Grbl_ESP32. The emulated controller does not have them, so
        // what answers for it here only acknowledges.
        for (const char *line : {"$/axes/x/steps_per_mm=81.5", "$/Axes/Y/Steps_Per_MM = 81.5", "$/axes/z/motor0/stepstick/direction_pin=gpio.4:low", "$X/StepsPerMm=81.5",
                                 "$Stepper/DirInvert=Y"}) {
            GrblBench b;
            CHECK(b.ready());
            b.command("zero");
            CHECK(b.finished(5) && !lost(b));
            b.firmware.named = true;
            b.machine->start({"$/axes/x/max_rate_mm_per_min=4000", "$/axes/x/acceleration_mm_per_sec2=200", "$X/MaxRate=4000", "$Laser/FullPower=1000"});
            CHECK(b.finished(5) && !lost(b));
            b.machine->start({line});
            CHECK(b.finished(5) && lost(b));
            b.command("zero");
            CHECK(b.finished(5) && !lost(b));
            b.machine->start({line});  // the value it has
            CHECK(b.finished(5) && !lost(b));
        }
    }
    {
        // Those whose value is no number, changed by another program.
        GrblBench b;
        b.firmware.by_name = {"$Stepper/DirInvert=X", "$Sta/SSID=workshop"};
        CHECK(b.ready());
        b.command("zero");
        CHECK(b.finished(5));
        b.firmware.by_name = {"$Stepper/DirInvert=X", "$Sta/SSID=home"};
        b.machine->start({"$$"});
        CHECK(b.finished(5) && !lost(b));
        b.firmware.by_name = {"$Stepper/DirInvert=XY", "$Sta/SSID=home"};
        b.machine->start({"$$"});
        CHECK(b.finished(5) && lost(b));
    }
    {
        // A rotary axis: "Set work zero" takes it too when its zero has moved, and leaves it alone otherwise.
        emulated::GrblSetup setup;
        setup.rotary = true;
        GrblBench b(setup);
        CHECK(b.ready());
        b.firmware.angle = 90;
        b.firmware.seam = 90;
        b.command("zero");
        CHECK(b.finished(5) && !lost(b) && axes(b) == "XYZ" && b.firmware.seam == 90);
        for (const char *line : {"$103=88.889", "$3=8"}) {
            b.machine->start({line, "$$"});
            CHECK(b.finished(5) && lost(b) && axes(b) == "XYZA");
            b.machine->start({"G10 L20 P1 X0 Y0 Z0"});  // the other three do not answer for it
            CHECK(b.finished(5) && lost(b));
            b.command("zero");
            CHECK(b.finished(5) && !lost(b) && axes(b) == "XYZ" && b.firmware.seam == b.firmware.angle);
        }
        b.firmware.written[103] = 100;
        b.machine->start({"$$"});
        CHECK(b.finished(5) && lost(b) && axes(b) == "XYZA");
    }
    {
        // A controller with three axes has no A to lose, and is not asked to zero it.
        GrblBench b;
        CHECK(b.ready());
        b.command("zero");
        CHECK(b.finished(5));
        b.machine->start({"$$"});
        CHECK(b.finished(5));
        b.machine->start({"$103=50", "$3=8"});
        CHECK(b.finished(5) && axes(b) == "XYZ" && !lost(b));
    }
    for (const auto &each : std::vector<std::pair<const char *, bool>>{{"$27=3", true}, {"$23=1", true}, {"$130=310", false}, {"$24=30", false}}) {
        // Where the machine counts from after homing. Work zero is where it was until then.
        emulated::GrblSetup setup;
        setup.homing = true;
        setup.homing_seconds = 2;
        GrblBench b(setup);
        CHECK(b.state("Alarm") && b.ready());
        b.command("home");
        CHECK(b.finished(10) && b.state("Idle", 2));
        b.command("zero");
        CHECK(b.finished(5));
        b.machine->start({each.first, "$$"});
        CHECK(b.finished(5) && !lost(b));
        b.command("home");
        CHECK(b.finished(10) && b.state("Idle", 2) && lost(b) == each.second);
        if (std::string(each.first) != "$23=1") continue;
        // X now homes to the end its travel is counted to: its travel moves it, and that of Y does not.
        b.command("zero");
        CHECK(b.finished(5) && !lost(b));
        b.machine->start({"$131=250", "$$"});
        CHECK(b.finished(5));
        b.command("home");
        CHECK(b.finished(10) && b.state("Idle", 2) && !lost(b));
        const double before = b.firmware.where(0);
        b.machine->start({"$130=310", "$$"});
        CHECK(b.finished(5) && !lost(b));
        b.command("home");
        CHECK(b.finished(10) && b.state("Idle", 2) && lost(b) && b.firmware.where(0) != before);
        // That end is as far from 0 as before, and so as many other steps: a zero set after its steps per millimetre were
        // corrected moves at the next homing. One of Y, which homes at 0, does not.
        for (const char *line : {"$101=81", "$100=81"}) {
            const bool moves = std::string(line) == "$100=81";
            b.command("zero");
            CHECK(b.finished(5) && !lost(b));
            b.machine->start({line, "$$"});
            CHECK(b.finished(5) && lost(b));
            b.command("zero");
            CHECK(b.finished(5) && !lost(b) && b.firmware.zero_holds());
            b.command("home");
            CHECK(b.finished(10) && b.state("Idle", 2) && lost(b) == moves && b.firmware.zero_holds() == !moves);
        }
    }
    {
        MarlinBench m;
        CHECK(m.ready());
        const auto zeroed = [&] {
            m.command("zero");
            return m.finished(5) && !lost(m);
        };
        CHECK(zeroed() && axes(m) == "XYZ" && m.firmware.executed.back() == "M400");
        for (const char *line : {"M502", "M501", "M92 A81", "M92A82", "M92 X81.123 A82"}) {
            m.machine->start({line});
            CHECK(m.finished(5) && lost(m));
            m.command("home");
            CHECK(m.finished(60) && lost(m));
            CHECK(zeroed());
        }
        CHECK(std::find(m.firmware.executed.begin(), m.firmware.executed.end(), "G92 X0 Y0 Z0 A0") != m.firmware.executed.end());
        m.machine->start({"M503"});  // two decimals of what was written: the same setting
        CHECK(m.finished(5) && !lost(m));
        m.machine->start({"M92 E95", "M92 A82", "M203 A50"});  // an extruder's steps, the value it has, and a feed
        CHECK(m.finished(5) && !lost(m));
        m.firmware.steps['A'] = 90;  // by another program
        m.machine->start({"M503"});
        CHECK(m.finished(5) && lost(m) && axes(m) == "XYZA");
    }
}

#ifndef _WIN32
// Two programs, or two copies of this one, never have one controller between them.
void one_program_a_port() {
    const int controller = ::posix_openpt(O_RDWR | O_NOCTTY);
    CHECK(controller >= 0 && ::grantpt(controller) == 0 && ::unlockpt(controller) == 0);
    const std::string port = ::ptsname(controller);
    {
        const auto first = kerfkite::server::open_serial(port);
        CHECK(!refusal([&] { kerfkite::server::open_serial(port); }).empty());
        first->write("?");
        char sent = 0;
        CHECK(::read(controller, &sent, 1) == 1 && sent == '?');
    }
    CHECK(refusal([&] { kerfkite::server::open_serial(port)->write("?"); }).empty());  // given back
    ::close(controller);
}
#endif

void asleep() {
    // The computer sleeps in the middle of a job: awake again, it does not go on with it.
    GrblBench b;
    CHECK(b.ready());
    b.machine->start(circle(3000, 0.2, 1500));
    b.pass(3);
    const size_t before = b.firmware.executed.size();
    b.clock.now = b.clock.now + 600;
    CHECK(b.finished(2));
    CHECK_TEXT(text(b.status().at("error")), "Status timeout");
    CHECK(b.firmware.resets == 1 && b.firmware.executed.size() < before + 40);
}

void probing() {
    GrblBench b;
    CHECK(b.ready());
    b.firmware.surface = -3.0;
    const std::vector<std::string> lines = {"G21", "G91", "G38.2 Z-15 F20", "G0 Z1", "G38.2 Z-2 F40", "G10 L20 P1 Z1.5", "G0 Z5", "G90"};
    b.machine->start_checked(lines);
    CHECK(b.finished(60));
    CHECK(b.status().at("error").is_null() && b.machine->probe_reports().size() == 2);
    CHECK(std::fabs(b.firmware.offset[2] - (-4.5)) < 1e-6);
    carried_out(b.firmware, lines);
    // A probe that finds nothing sets no zero.
    b.firmware.surface = -500.0;
    const double before = b.firmware.offset[2];
    b.machine->start_checked(lines);
    CHECK(b.finished(60));
    CHECK_TEXT(text(b.status().at("error")), "ALARM:5 (the probe did not touch");
    CHECK(b.firmware.offset[2] == before);
}

void positions() {
    GrblBench b;
    CHECK(b.ready());
    b.command("jog", jog("X", 10, 1000));
    CHECK(b.finished(5));
    b.command("zero");
    CHECK(b.finished(5));
    b.command("jog", jog("X", 5, 1000));
    CHECK(b.finished(5));
    b.pass(6);
    const Json status = b.status();
    CHECK(std::fabs(status.at("position").at("x").get<double>() - 15) < 1e-6);
    CHECK(std::fabs(status.at("work_position").at("x").get<double>() - 5) < 1e-6);
    CHECK(text(status.at("work_position").at("basis")) == "WPos");
}

// ---- through the server ---------------------------------------------------------------------------------------

struct Server {
    explicit Server(Gate &gate) : studio(physical(), gate.options(true)) {}
    static Options physical() {
        Options options;
        options.enable_hardware = true;
        return options;
    }
    Json call(const char *method, const std::string &path, const Json &data = Json::object()) {
        kerfkite::http::Request r;
        r.method = method;
        r.path = r.target = path;
        r.headers.emplace_back("host", "127.0.0.1");
        r.headers.emplace_back("content-type", "application/json");
        r.headers.emplace_back("x-studio-token", token);
        if (r.method == "POST") r.body = data.dump();
        return Json::parse(studio.handle(r).body);
    }
    Studio studio;
    std::string token;
};

void lost_position() {
    // A job is not run where the controller no longer knows its work zero.
    emulated::Clock clock;
    emulated::Grbl firmware(clock, emulated::GrblSetup());
    Gate gate(firmware, clock);
    Server s(gate);
    s.token = text(s.call("GET", "/api/session").at("token"));
    Json port = Json::object();
    port["port"] = "FAKE";
    CHECK(s.call("POST", "/api/connect", port).contains("ok"));
    const auto until = [&](const std::function<bool(const Json &)> &done, double seconds) {
        return gate.until([&] { return done(s.call("GET", "/api/status")); }, seconds);
    };
    CHECK(until([](const Json &state) { return state.at("ready") == Json(true) && state.at("state") == Json("Idle"); }, 10));
    const Json run = Json::parse(R"({"confirmed": true, "project": {"mode": "router", "operation": "line", "paths": [[[10, 10], [60, 10]]],
        "width": 200, "height": 150, "feed": 600, "plunge": 200, "power": 1000, "tool_diameter": 3, "depth": 1, "step": 1, "safe": 5,
        "stock_thickness": 5}})");
    CHECK_TEXT(text(s.call("POST", "/api/run", run).at("error")), "work zero");
    Json zero = Json::object();
    zero["action"] = "zero";
    CHECK(s.call("POST", "/api/command", zero).contains("ok"));
    CHECK(until([](const Json &state) { return state.at("active") == Json(false) && state.at("position_lost") == Json(false); }, 5));
    const Json started = s.call("POST", "/api/run", run);
    CHECK(started.contains("lines"));
    CHECK(until([](const Json &state) { return state.at("active") == Json(false); }, 120));
    CHECK(s.call("GET", "/api/status").at("error").is_null());
    CHECK(firmware.resets == 0 && !firmware.spindle);
    gate.open();
    s.studio.device().disconnect();
}

void home_from_the_phone() {
    // A controller that starts locked is brought back from the phone by homing, and by nothing else.
    emulated::Clock clock;
    emulated::GrblSetup setup;
    setup.homing = true;
    emulated::Grbl firmware(clock, setup);
    Gate gate(firmware, clock);
    Server s(gate);
    s.token = text(s.call("GET", "/api/session").at("token"));
    Json port = Json::object();
    port["port"] = "FAKE";
    CHECK(s.call("POST", "/api/connect", port).contains("ok"));
    Json enable = Json::object();
    enable["action"] = "enable";
    const Json pairing = s.call("POST", "/api/phone-monitor", enable);
    const auto phone = [&](const char *method, const std::string &path, const Json &data = Json::object()) {
        kerfkite::http::Request r;
        r.method = method;
        r.path = r.target = path;
        r.headers.emplace_back("content-type", "application/json");
        r.headers.emplace_back("authorization", "Bearer " + text(pairing.at("token")));
        if (r.method == "POST") r.body = data.dump();
        return Json::parse(s.studio.monitor().handle(r).body);
    };
    int serial = 10;
    const auto action = [&](const std::string &name) {
        Json body = Json::object();
        body["action"] = name;
        body["request_id"] = "1d6b7c1e-0f3a-4c5b-8d2e-7a9b0c1d2e" + std::to_string(serial++);
        const Json seen = phone("GET", "/api/status");
        body["control_epoch"] = seen.at("control_epoch");
        body["as_of"] = seen.at("as_of");
        if (name == "jog") {
            body["axis"] = "X";
            body["distance"] = 1;
            body["feed"] = 500;
        }
        return phone("POST", "/api/pendant", body);
    };
    const auto until = [&](const std::function<bool(const Json &)> &done, double seconds) {
        return gate.until([&] { return done(phone("GET", "/api/status")); }, seconds);
    };
    CHECK(until([](const Json &state) { return state.at("state") == Json("Alarm") && state.at("recoverable") == Json(true); }, 10));
    CHECK(phone("GET", "/api/status").at("position_lost") == Json(true));
    CHECK_TEXT(text(action("jog").at("error")), "ready controller");
    CHECK_TEXT(text(action("zero").at("error")), "ready controller");
    CHECK(action("home").contains("ok"));
    CHECK(until([](const Json &state) { return state.at("state") == Json("Idle") && state.at("active") == Json(false); }, 60));
    CHECK(phone("GET", "/api/status").at("position_lost") == Json(false));
    CHECK(action("jog").contains("ok"));
    CHECK(firmware.resets == 0);
    gate.open();
    s.studio.device().disconnect();
}

// What a macro, or a button on the machine, leaves behind for what is run after it.
void left_behind() {
    emulated::Clock clock;
    emulated::Grbl firmware(clock, emulated::GrblSetup());
    Gate gate(firmware, clock);
    Server s(gate);
    s.token = text(s.call("GET", "/api/session").at("token"));
    CHECK(s.call("POST", "/api/connect", Json::parse(R"({"port": "FAKE"})")).contains("ok"));
    const auto idle = [&](double seconds) {
        return gate.until([&] {
            const Json state = s.call("GET", "/api/status");
            return state.at("ready") == Json(true) && state.at("state") == Json("Idle") && state.at("active") == Json(false);
        }, seconds);
    };
    CHECK(idle(10));
    CHECK(s.call("POST", "/api/setup/macro", Json::parse(R"({"confirmed": true, "lines": ["G0 X30 Y20 Z20", "G10 L20 P1 X0 Y0 Z0"]})")).contains("ok"));
    CHECK(idle(30));
    // The zero is at 30, 20, 20; the stock's surface 0.2 mm below it.
    firmware.surface = 19.8;
    const Json macro = Json::parse(R"({"confirmed": true, "lines": ["G55 G20 G91 G93", "M3 S500"]})");
    CHECK(s.call("POST", "/api/setup/macro", macro).contains("ok"));
    CHECK(idle(10));
    const Json project = Json::parse(R"({"mode": "router", "operation": "line", "paths": [[[10, 10], [30, 10]]],
        "width": 200, "height": 150, "feed": 600, "plunge": 200, "power": 1000, "tool_diameter": 3, "depth": 1, "step": 1, "safe": 5,
        "stock_thickness": 5})");
    Json probe = Json::parse(R"({"confirmed": true, "spacing": 20, "feed": 100})");
    probe["project"] = project;
    CHECK(s.call("POST", "/api/level/probe", probe).contains("ok"));
    double lowest = 100;
    CHECK(gate.until([&] {
        lowest = std::min(lowest, firmware.where(2));
        return s.call("GET", "/api/status").at("active") == Json(false);
    }, 120));
    CHECK(s.call("GET", "/api/status").at("error").is_null());
    CHECK(lowest > 19.7);  // probed where work zero is, not where G55 is
    CHECK(s.call("POST", "/api/level/collect").contains("ok"));
    CHECK(idle(10));
    CHECK(std::fabs(firmware.offset[2] - 19.8) < 1e-6);
    // A touch plate, at the feed that was asked for.
    CHECK(s.call("POST", "/api/setup/macro", macro).contains("ok"));
    CHECK(idle(10));
    CHECK(s.call("POST", "/api/setup/probe", Json::parse(R"({"confirmed": true, "thickness": 10, "feed": 150, "slow_feed": 40})")).contains("ok"));
    const double from = clock.now;
    gate.until([] { return false; }, 0.5);
    CHECK(!firmware.spindle);
    CHECK(idle(60));
    CHECK(s.call("GET", "/api/status").at("error").is_null());
    CHECK(clock.now - from > 2.3);  // 2.2 mm at 150 mm/min and 1 mm at 40
    gate.open();
    s.studio.device().disconnect();
}

void held_at_the_machine() {
    // The feed hold button of a machine that stands idle: Resume answers for it, as for the safety door.
    GrblBench b;
    CHECK(b.ready());
    b.firmware.press('!');
    CHECK(b.state("Hold", 2));
    b.pass(30);
    CHECK(b.status().at("error").is_null());
    CHECK(refusal([&] { b.command("resume"); }).empty());
    CHECK(b.state("Idle", 2));
    b.machine->start({"G90", "G1 X10 F600", "M5"});
    CHECK(b.finished(10) && b.status().at("error").is_null() && b.firmware.resets == 0);
}

void inches() {
    // A controller that reports in inches ($13=1): its positions and probe contacts are taken as what they are.
    GrblBench b;
    b.firmware.written[13] = 1;
    CHECK(b.ready());
    b.command("jog", jog("X", 10, 1000));
    CHECK(b.finished(5));
    b.command("zero");
    CHECK(b.finished(5));
    b.command("jog", jog("X", 5, 1000));
    CHECK(b.finished(5));
    b.pass(6);
    const Json status = b.status();
    CHECK(std::fabs(status.at("position").at("x").get<double>() - 15) < 0.002);
    CHECK(std::fabs(status.at("work_position").at("x").get<double>() - 5) < 0.003);
    b.firmware.surface = -3.0;
    b.machine->start_checked({"G21", "G90", "G38.2 Z-15 F200"});
    CHECK(b.finished(60) && b.machine->probe_reports().size() == 1);
    double x = 0, y = 0, z = 0;
    CHECK(std::sscanf(b.machine->probe_reports().at(0).c_str(), "[PRB:%lf,%lf,%lf:1]", &x, &y, &z) == 3);
    CHECK(std::fabs(x - 15) < 0.002 && std::fabs(z + 3) < 0.002);
}

void temporary_zero() {
    // A work zero set with G92 is gone after a reset, and so after every stop.
    GrblBench b;
    CHECK(b.ready());
    b.command("zero");
    CHECK(b.finished(5));
    b.command("jog", jog("X", 10, 1000));
    CHECK(b.finished(5));
    const auto stopped = [&] {
        b.command("reset");
        CHECK(b.until([&] { return b.status().at("recoverable") == Json(true); }, 10));
        b.command("unlock");
        CHECK(b.finished(5) && b.state("Idle", 2));
        return b.status().at("position_lost") == Json(true);
    };
    CHECK(!stopped());
    b.machine->start({"G92 X0 Y0"});
    CHECK(b.finished(5) && b.status().at("position_lost") == Json(false));
    CHECK(stopped());
    b.command("zero");
    CHECK(b.finished(5) && b.status().at("position_lost") == Json(false));
    CHECK(!stopped());
    // G92.1 takes it back without a reset.
    b.machine->start({"G92 X0 Y0"});
    CHECK(b.finished(5));
    b.machine->start({"G92.1"});
    CHECK(b.finished(5) && b.status().at("position_lost") == Json(true));
}

void marlin_touch_plate() {
    // The spindle that a macro left on is stopped before the cutter goes down onto the plate, by a Marlin that has one.
    for (const bool has_spindle : {true, false}) {
        emulated::Clock clock;
        emulated::MarlinSetup setup;
        setup.has_spindle = has_spindle;
        emulated::Marlin firmware(clock, setup);
        Gate gate(firmware, clock);
        Server s(gate);
        s.token = text(s.call("GET", "/api/session").at("token"));
        CHECK(s.call("POST", "/api/connect", Json::parse(R"({"port": "FAKE", "protocol": "marlin"})")).contains("ok"));
        const auto idle = [&] {
            return gate.until([&] {
                const Json state = s.call("GET", "/api/status");
                return state.at("ready") == Json(true) && state.at("active") == Json(false);
            }, 60);
        };
        CHECK(idle());
        if (has_spindle) CHECK(s.call("POST", "/api/setup/macro", Json::parse(R"({"confirmed": true, "lines": ["M3 S1000"]})")).contains("ok") && idle() && firmware.spindle);
        CHECK(s.call("POST", "/api/setup/probe", Json::parse(R"({"confirmed": true, "thickness": 10})")).contains("ok"));
        CHECK(gate.until([&] { return !firmware.executed.empty() && firmware.executed.back().compare(0, 3, "G38") == 0; }, 20) && !firmware.spindle);
        CHECK(idle() && s.call("GET", "/api/status").at("error").is_null());
        gate.open();
        s.studio.device().disconnect();
    }
}

void switched_off() {
    // A controller with a USB port of its own, switched off and on between two connections: nobody hears its banner, and
    // it counts from where it stands. One that kept its power still knows where it is.
    // One set to $10=0 gives its position in work coordinates, and where their zero is now and then.
    for (const bool work : {false, true})
    for (const char *how : {"kept", "off", "off, and stopped", "in a job"}) {
        const bool stopped = std::string(how) == "off, and stopped", job = std::string(how) == "in a job";
        Unplugged<emulated::Grbl> b{emulated::GrblSetup()};
        if (work) b.firmware.written[10] = 0;
        const auto does = [&](const std::vector<std::string> &lines) {
            b.machine->start(lines);
            return b.until([](const Json &state) { return state.at("active") == Json(false); });
        };
        b.machine->connect("FAKE");
        CHECK(b.ready());
        if (!job) CHECK(does({"G0 X30 Y20"}));
        CHECK(does({"G10 L20 P1 X0 Y0 Z0"}) && b.machine->status().at("position_lost") == Json(false));
        if (job) b.machine->start({"G4 P1000", "G0 X5"});  // the last it says is that it has not moved
        else CHECK(does({"G0 X5"}));
        b.out = true;
        CHECK(b.until([](const Json &state) { return state.at("connected") == Json(false); }));
        if (std::string(how) != "kept") b.firmware.lose_power();
        b.firmware.keeps_offset_back(35);  // until after its settings are read
        std::atomic<bool> ready_too_soon{false};  // before anybody could tell
        b.watch = [&](const Json &state) {
            if (state.at("ready") == Json(true) && state.at("position_lost") != Json(std::string(how) != "kept")) ready_too_soon = true;
        };
        b.out = false;
        b.machine->connect("FAKE");
        if (stopped) {
            b.machine->command("reset", Json::object());
            CHECK(b.until([](const Json &state) { return state.at("recoverable") == Json(true); }));
            b.machine->command("unlock", Json::object());
        }
        CHECK(b.ready());
        CHECK(b.machine->status().at("position_lost") == Json(std::string(how) != "kept"));
        CHECK(!ready_too_soon);
        CHECK(b.firmware.zero_holds() == (std::string(how) == "kept"));
        b.machine->disconnect();
    }
    // Firmware built never to say where its work zero is can be used all the same, once that has been set.
    Unplugged<emulated::Grbl> quiet{emulated::GrblSetup()};
    quiet.firmware.written[10] = 0;
    quiet.firmware.keeps_offset_back(1000000);
    quiet.machine->connect("FAKE");
    CHECK(quiet.ready() && quiet.machine->status().at("position_lost") == Json(true));
    quiet.machine->command("zero", Json::object());
    CHECK(quiet.until([](const Json &state) { return state.at("active") == Json(false); }) && quiet.machine->status().at("position_lost") == Json(false));
}

void silent_when_idle() {
    // The machine's power is cut while nothing runs, and the port stays: it is not shown as idle, nor ready to run.
    GrblBench b;
    CHECK(b.ready() && b.state("Idle", 2));
    b.firmware.without_power = true;
    b.pass(5);
    CHECK(text(b.status().at("state")) == "Not answering");
    CHECK(!refusal([&] { b.machine->start({"M5"}); }).empty());
    b.firmware.without_power = false;
    CHECK(b.state("Idle", 2) && refusal([&] { b.machine->start({"M5"}); }).empty() && b.finished(5));
}

void homed_after_zero() {
    // Unlocked instead of homed, and work zero set: homing then makes the controller count from elsewhere, and the zero moves.
    emulated::GrblSetup setup;
    setup.homing = true;
    setup.homing_seconds = 2;
    GrblBench b(setup);
    const auto does = [&](const char *name) {
        b.command(name);
        CHECK(b.finished(10) && b.state("Idle", 2));
        return b.status().at("position_lost") == Json(true);
    };
    CHECK(b.state("Alarm") && b.ready());
    CHECK(does("unlock") && !does("zero"));
    const double origin = b.firmware.offset[2], stood = b.firmware.where(2);
    CHECK(does("home"));
    CHECK(b.firmware.offset[2] == origin && b.firmware.where(2) != stood);
    // Set on a machine that has homed it stays, through a stop in a move too, once homed again.
    CHECK(!does("zero") && !does("home"));
    b.machine->start({"G0 X50", "G1 X100 F500"});
    b.pass(2);
    b.command("reset");
    CHECK(b.until([&] { return b.status().at("recoverable") == Json(true); }, 5) && b.status().at("position_lost") == Json(true));
    CHECK(!does("home"));
}

void tool_length() {
    // Z zero set while a macro's G43.1 was in use: a reset, or G49, takes the length away and Z zero is elsewhere.
    for (const bool stop : {true, false}) {
        GrblBench b;
        CHECK(b.ready());
        b.machine->start({"G0 Z20", "G43.1 Z8"});
        CHECK(b.finished(10));
        b.command("zero");
        CHECK(b.finished(5) && b.status().at("position_lost") == Json(false));
        b.pass(6);
        CHECK(b.status().at("work_position").at("z") == Json(0.0));
        if (stop) {
            b.command("reset");
            CHECK(b.until([&] { return b.status().at("recoverable") == Json(true); }, 5));
            b.command("unlock");
        } else {
            b.machine->start({"G49"});
        }
        CHECK(b.finished(5));
        b.pass(6);
        CHECK(b.status().at("work_position").at("z") == Json(8.0));
        CHECK(b.status().at("position_lost") == Json(true));
        b.command("zero");
        CHECK(b.finished(5) && b.status().at("position_lost") == Json(false));
    }
}

void marlin_homes() {
    // Marlin's homing forgets what G92 set: work zero is then where it homed, not on the stock.
    MarlinBench m;
    CHECK(m.ready());
    m.command("zero");
    CHECK(m.finished(5) && m.status().at("position_lost") == Json(false));
    m.command("home");
    CHECK(m.finished(60) && m.status().at("position_lost") == Json(true));
    m.command("zero");
    CHECK(m.finished(5) && m.status().at("position_lost") == Json(false));
    m.machine->start({"G28 Z"});
    CHECK(m.finished(60) && m.status().at("position_lost") == Json(true));
    m.machine->start({"G92 Z0"});
    CHECK(m.finished(5) && m.status().at("position_lost") == Json(false));
}

// A link that does not take what is written to it, for as long as it is stuck.
class StuckLink : public emulated::EmulatedLink {
public:
    StuckLink(emulated::Firmware &firmware, std::atomic<bool> &stuck) : EmulatedLink(firmware, 0.01), stuck_(stuck) {}
    void write(const std::string &bytes) override {
        if (stuck_ && (bytes == "\x18" || bytes == "!" || bytes == "M112\n")) throw std::runtime_error("Write timeout");
        EmulatedLink::write(bytes);
    }

private:
    std::atomic<bool> &stuck_;
};

void stop_that_cannot_be_written() {
    // The port does not take the stop: nothing more is sent all the same, and the stop is sent again.
    for (const char *action : {"reset", "hold"}) {
        emulated::Clock clock;
        emulated::Grbl firmware(clock, emulated::GrblSetup());
        Gate gate(firmware, clock);
        std::atomic<bool> stuck{false};
        MachineOptions options = gate.options(true);
        options.open = [&](const std::string &) { return std::make_unique<StuckLink>(firmware, stuck); };
        const std::unique_ptr<Machine> machine = grbl_machine(options, {"$I"});
        machine->connect("FAKE");
        CHECK(gate.until([&] { return machine->status().at("ready") == Json(true); }, 10));
        machine->start(circle(3000, 0.2, 1500));
        gate.until([] { return false; }, 2);
        stuck = true;
        refusal([&] { machine->command(action, Json::object()); });
        const size_t sent = firmware.executed.size();
        gate.until([] { return false; }, 0.5);
        stuck = false;
        gate.until([] { return false; }, 20);
        CHECK(firmware.executed.size() < sent + 40);
        CHECK(machine->status().at("active") == Json(false) && !machine->status().at("error").is_null());
        CHECK(firmware.resets == 1 && firmware.state() != "Run");
        gate.open();
        machine->disconnect();
    }
}

void connect_in_a_job() {
    // Connect, pressed in a second window while a job runs, does not end the job.
    emulated::Clock clock;
    emulated::Grbl firmware(clock, emulated::GrblSetup());
    Gate gate(firmware, clock);
    Server s(gate);
    s.token = text(s.call("GET", "/api/session").at("token"));
    const Json port = Json::parse(R"({"port": "FAKE"})");
    CHECK(s.call("POST", "/api/connect", port).contains("ok"));
    CHECK(gate.until([&] { return s.call("GET", "/api/status").at("ready") == Json(true) && s.call("GET", "/api/status").at("state") == Json("Idle"); }, 10));
    CHECK(s.call("POST", "/api/setup/macro", Json::parse(R"({"confirmed": true, "lines": ["G91", "G1 X100 F600", "G90"]})")).contains("ok"));
    gate.until([] { return false; }, 1);
    CHECK_TEXT(text(s.call("POST", "/api/connect", port).at("error")), "running");
    CHECK(gate.until([&] { return s.call("GET", "/api/status").at("active") == Json(false); }, 30));
    CHECK(firmware.resets == 0 && std::fabs(firmware.where(0) - 100) < 1e-6);
    gate.open();
    s.studio.device().disconnect();
}

void marlin_dwell() {
    // G4 P2000 is two seconds to Marlin, and not the time a dead controller is waited for.
    emulated::MarlinSetup silent;
    silent.keepalive = 0;
    MarlinBench m(silent);
    CHECK(m.ready());
    m.machine->start({"G4 P2000", "G1 X10 F600"});
    m.pass(0.5);
    m.firmware.killed = true;
    CHECK(m.finished(400));
    CHECK_TEXT(text(m.status().at("error")), "timeout");
}

void first_reason() {
    // What stopped Marlin stays on show when the firmware says that it has stopped.
    MarlinBench m;
    CHECK(m.ready());
    m.machine->start({"G1 X100 F600"});
    m.pass(1);
    m.command("reset");
    m.pass(5);
    CHECK_TEXT(text(m.status().at("error")), "emergency abort requested");
    CHECK(m.firmware.resets == 1);
}

void named_reasons() {
    // ALARM:10 is another thing to each firmware.
    for (const auto &each : std::vector<std::pair<const char *, const char *>>{{"GrblHAL 1.1f ['$' or '$HELP' for help]", "the emergency stop is pressed"},
                                                                               {"Grbl 3.7 [FluidNC v3.7.8 (wifi) '$' for help]", "the spindle"},
                                                                               {"Grbl 1.1h ['$' for help]", "the second limit switch"}}) {
        emulated::GrblSetup setup;
        setup.banner = {"", each.first};
        GrblBench b(setup);
        CHECK(b.ready());
        b.firmware.press_emergency_stop();
        b.pass(1);
        CHECK_TEXT(text(b.status().at("error")), each.second);
    }
    // A Marlin that was stopped answers nothing until it is reset: connecting again says so.
    MarlinBench m;
    CHECK(m.ready());
    m.command("reset");
    m.pass(3);
    CHECK(m.firmware.killed);
    m.gate.open();
    m.machine->disconnect();
    m.gate.close();
    m.machine->connect("FAKE");
    CHECK(m.until([&] { return !m.status().at("error").is_null(); }, 30));
    CHECK_TEXT(text(m.status().at("error")), "has to be reset");
}

void back_from_a_stop() {
    const auto returns = [](GrblBench &b) {
        CHECK(b.until([&] { return b.status().at("recoverable") == Json(true); }, 5));
        CHECK(refusal([&] { b.command("unlock"); }).empty());
        CHECK(b.finished(5) && b.state("Idle", 2) && b.status().at("error").is_null());
        b.machine->start({"G90", "G1 X10 F600", "M5"});
        CHECK(b.finished(10) && b.status().at("error").is_null());
    };
    {
        // Stopped, the door opened to look at the work, and closed.
        GrblBench b;
        CHECK(b.ready());
        b.command("reset");
        b.pass(3);
        b.firmware.open_door(true);
        b.pass(3);
        CHECK(b.status().at("recoverable") == Json(false));
        b.firmware.open_door(false);
        returns(b);
        CHECK(b.firmware.resumes == 0);
    }
    {
        // Stopped with the door still open: the controller holds again after its reset, and tells nothing of itself.
        GrblBench b;
        CHECK(b.ready());
        b.machine->start({"G90", "G1 X100 F600"});
        b.pass(1);
        b.firmware.open_door(true);
        CHECK(b.state("Door open", 2));
        b.pass(1);
        b.command("reset");
        b.pass(25);
        const double stood = b.firmware.moved;
        b.firmware.open_door(false);
        returns(b);
        CHECK(b.firmware.moved < stood + 10.1 && b.firmware.resumes == 0);
    }
    {
        // Stopped, and the machine's own hold button pressed.
        GrblBench b;
        CHECK(b.ready());
        b.command("reset");
        b.pass(3);
        b.firmware.press('!');
        b.pass(1);
        returns(b);
        CHECK(b.firmware.resumes == 0);
    }
    {
        // Stopped, and a limit switch touched: Grbl answers nothing until it is reset again.
        GrblBench b;
        CHECK(b.ready());
        b.command("reset");
        b.pass(3);
        b.firmware.hit_limit_switch();
        b.pass(1);
        returns(b);
        CHECK(b.firmware.resets == 2);
    }
}

void opened_while_resuming() {
    // The door opened just after Resume: a new hold, which another Resume answers for.
    const std::vector<std::string> lines = circle(1500, 0.2, 1500);
    GrblBench b;
    CHECK(b.ready());
    b.machine->start(lines);
    b.pass(2);
    b.command("hold");
    CHECK(b.state("Hold", 2));
    b.command("resume");
    b.pass(0.02);
    b.firmware.open_door(true);
    b.pass(20);
    CHECK(text(b.status().at("state")) == "Door open");
    b.firmware.open_door(false);
    CHECK(b.state("Hold", 2));
    b.pass(20);
    CHECK(b.status().at("error").is_null() && b.status().at("active") == Json(true));
    CHECK(refusal([&] { b.command("resume"); }).empty());
    CHECK(b.finished(60) && b.status().at("error").is_null() && b.firmware.resets == 0);
    carried_out(b.firmware, lines);
}

void held_while_resuming() {
    // The machine's own hold button, pressed just after Resume: the job is held, not thrown away.
    const std::vector<std::string> lines = circle(1500, 0.2, 1500);
    GrblBench b;
    CHECK(b.ready());
    b.machine->start(lines);
    b.pass(2);
    b.command("hold");
    CHECK(b.state("Hold", 2));
    b.command("resume");
    b.pass(0.02);
    b.firmware.press('!');
    b.pass(40);
    CHECK(text(b.status().at("state")) == "Hold" && b.status().at("error").is_null() && b.status().at("active") == Json(true));
    CHECK(refusal([&] { b.command("resume"); }).empty());
    CHECK(b.finished(60) && b.status().at("error").is_null() && b.firmware.resets == 0);
    carried_out(b.firmware, lines);
}

void tool_change() {
    // A macro with M6 on a grblHAL that waits for the operator to change the tool: Resume answers for it, whenever.
    emulated::GrblSetup setup;
    setup.changes_tools = true;
    GrblBench b(setup);
    CHECK(b.ready());
    const std::vector<std::string> lines = {"G90", "G0 Z20", "T2 M6", "G0 X10", "M5"};
    b.machine->start(lines);
    b.pass(60);
    CHECK(text(b.status().at("state")) == "Hold" && b.status().at("error").is_null() && b.status().at("active") == Json(true));
    CHECK(b.firmware.at[0] == 0);
    CHECK(refusal([&] { b.command("resume"); }).empty());
    CHECK(b.finished(10) && b.status().at("error").is_null() && b.firmware.resets == 0);
    carried_out(b.firmware, lines);
}

void other_coordinates() {
    // After a macro that ends in G55 the position shown is G55's. Work zero is then set for the job, which begins in G54,
    // and shown as 0 where it was set.
    GrblBench b;
    CHECK(b.ready());
    b.machine->start({"G0 X30 Y20", "G55"});
    CHECK(b.finished(20));
    b.command("zero");
    CHECK(b.finished(5));
    b.command("jog", jog("X", 5, 1000));
    CHECK(b.finished(5));
    b.pass(6);
    CHECK(b.firmware.offset[0] == 30 && b.firmware.offset[1] == 20);
    CHECK(b.status().at("work_position").at("x") == Json(5.0) && b.status().at("work_position").at("y") == Json(0.0));
    // Also when the controller was left in them before this connection.
    Unplugged<emulated::Grbl> u{emulated::GrblSetup()};
    const auto does = [&](const std::vector<std::string> &lines) {
        u.machine->start(lines);
        return u.until([](const Json &state) { return state.at("active") == Json(false); });
    };
    u.machine->connect("FAKE");
    CHECK(u.ready() && does({"G0 X30 Y20", "G55"}));
    u.out = true;
    CHECK(u.until([](const Json &state) { return state.at("connected") == Json(false); }));
    u.out = false;
    u.machine->connect("FAKE");
    CHECK(u.ready());
    u.machine->command("zero", Json::object());
    CHECK(u.until([](const Json &state) { return state.at("active") == Json(false); }));
    const double since = u.clock.now;
    CHECK(u.until([&](const Json &) { return u.clock.now > since + 6; }));
    CHECK(u.firmware.offset[0] == 30 && u.machine->status().at("work_position").at("x") == Json(0.0));
}

void hold_of_a_locked_machine() {
    for (const bool during : {false, true}) {
        // Hold, pressed before or while the machine homes, neither stops the homing nor is taken for a hold that failed.
        emulated::GrblSetup setup;
        setup.homing = true;
        GrblBench b(setup);
        CHECK(b.state("Alarm") && b.ready());
        if (!during) b.command("hold");
        b.pass(1);
        b.command("home");
        b.pass(1);
        if (during) b.command("hold");
        b.pass(30);
        CHECK(b.status().at("error").is_null() && b.firmware.resets == 0);
        CHECK(text(b.status().at("state")) == (during ? "Hold" : "Idle"));
        if (during) b.command("resume");
        CHECK(b.finished(5) && b.state("Idle", 2));
        b.machine->start({"G90", "G1 X10 F600", "M5"});
        CHECK(b.finished(10) && b.status().at("error").is_null());
    }
}

void unheard_hold() {
    // Hold, sent while the controller writes a work zero and hears nothing, is sent again until it is confirmed.
    emulated::GrblSetup setup;
    setup.write_seconds = 1.5;
    GrblBench b(setup);
    CHECK(b.ready());
    b.gate.between = [&b, sent = false]() mutable {
        if (!sent && b.firmware.deaf()) sent = true, b.command("hold");
    };
    const std::vector<std::string> lines = {"G90", "G10 L20 P1 Z0", "G1 X20 F600", "M5"};
    b.machine->start(lines);
    CHECK(b.state("Hold", 5));
    b.pass(20);
    CHECK(b.status().at("error").is_null() && b.firmware.moved == 0);
    b.command("resume");
    CHECK(b.finished(10) && b.status().at("error").is_null() && b.firmware.resets == 0);
    carried_out(b.firmware, lines);
}


void left_turning() {
    // A macro that started the spindle, or lit a laser, and then the connection given up: nobody could turn it off.
    for (const char *line : {"M3 S1000", "M4 S200", "G1 X1 F600 M3 S500", "M3 S900 ; M5 later", "m3 s900 (M5 later)"}) {
        GrblBench b;
        CHECK(b.ready());
        b.machine->start({line});
        CHECK(b.finished(5) && b.firmware.spindle);
        b.gate.open();
        b.machine->disconnect();
        b.firmware.pause(1);
        CHECK(!b.firmware.spindle && b.firmware.resets == 0);
    }
    MarlinBench m;
    CHECK(m.ready());
    m.machine->start({"M3 S1000"});
    CHECK(m.finished(5) && m.firmware.spindle);
    m.gate.open();
    m.machine->disconnect();
    m.firmware.pause(1);
    CHECK(!m.firmware.spindle && !m.firmware.killed);
}

void cable_pulled() {
    std::vector<std::string> lines = {"G90", "M3 S1000", "G1 F600"};
    for (int i = 0; i < 4000; ++i) lines.push_back(i % 2 ? "G1 X0" : "G1 X20");
    lines.push_back("M5");  // more than it holds
    Unplugged<emulated::Grbl> b{emulated::GrblSetup()};
    b.pull(lines);
    CHECK(b.ready() && b.until([](const Json &state) { return state.at("state") == Json("Idle"); }));
    CHECK(b.firmware.resets == 0 && b.machine->status().at("error").is_null() && b.firmware.spindle);
    b.machine->disconnect();
    b.firmware.pause(1);
    CHECK(!b.firmware.spindle);

    // Marlin says nothing of its moves: it is ready when they are over, and not before.
    Unplugged<emulated::Marlin> m{emulated::MarlinSetup()};
    m.pull(lines);
    CHECK(m.ready() && m.machine->status().at("error").is_null());
    const double stood = m.firmware.moved;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(m.firmware.moved == stood && m.firmware.executed.size() < 4000 && m.firmware.spindle);
    m.machine->disconnect();
    m.firmware.pause(1);
    CHECK(!m.firmware.spindle);
}

void held_while_connecting() {
    // Connected while it still moves, or stands held, from before: it is waited for, and Hold and Resume work. Its power cut
    // meanwhile, it is not waited for.
    std::vector<std::string> lines = {"G90", "M3 S1000", "G1 F30"};
    for (int i = 0; i < 4000; ++i) lines.push_back(i % 2 ? "G1 X0" : "G1 X20");
    for (const char *how : {"held after", "held before", "power cut"}) {
        Unplugged<emulated::Grbl> b{emulated::GrblSetup()};
        const auto state = [&](const char *name) {
            return b.until([&](const Json &now) { return now.at("state") == Json(name); });
        };
        b.pull(lines);
        if (std::string(how) == "power cut") {
            CHECK(state("Run"));
            b.firmware.without_power = true;
            CHECK(b.until([](const Json &now) { return !now.at("error").is_null(); }));
            CHECK_TEXT(text(b.machine->status().at("error")), "did not answer");
            continue;
        }
        if (std::string(how) == "held before") b.firmware.press('!');
        else CHECK(state("Run") && refusal([&] { b.machine->command("hold", Json::object()); }).empty());
        CHECK(state("Hold"));
        const double stood = b.firmware.moved, since = b.clock.now;
        CHECK(b.until([&](const Json &) { return b.clock.now > since + 60; }));
        CHECK(b.firmware.moved == stood && b.firmware.resets == 0 && b.machine->status().at("error").is_null());
        CHECK(refusal([&] { b.machine->command("resume", Json::object()); }).empty());
        // On a slow computer it can have finished what it held before it is looked at.
        CHECK(b.until([&](const Json &now) { return b.firmware.moved > stood + 1 && (now.at("state") == Json("Run") || now.at("state") == Json("Idle")); }));
        CHECK(b.firmware.resets == 0);
        b.machine->command("reset", Json::object());  // and Stop too
        CHECK(b.until([](const Json &now) { return now.at("recoverable") == Json(true); }) && !b.firmware.spindle);
    }
    // The same when the machine's hold button is pressed as its settings are asked for.
    for (int late = 0; late < 40; ++late) {
        GrblBench b;
        b.pass(0.18 + 0.002 * late);
        b.firmware.press('!');
        CHECK(b.state("Hold", 2));
        b.pass(25);
        CHECK(b.firmware.resets == 0 && b.status().at("error").is_null() && refusal([&] { b.command("resume"); }).empty());
        CHECK(b.ready() && b.state("Idle", 2));
    }
    // Or its door is open: it is waited for until that is closed.
    GrblBench b;
    b.firmware.open_door(true);
    CHECK(b.state("Door open", 2));
    b.pass(40);
    b.firmware.open_door(false);
    CHECK(b.state("Hold", 2) && b.firmware.resets == 0 && b.status().at("error").is_null());
    CHECK(refusal([&] { b.command("resume"); }).empty() && b.ready() && b.state("Idle", 2));
}

#ifndef _WIN32
// The workstation told to end (Ctrl+C, a log-out) in the middle of a job stops the machine before it goes.
void told_to_end() {
    // At a log-out the system and the launcher both tell it to, a moment apart: at any moment it must not end sooner for it.
    for (const int again : {-1, -1, 0, 100, 300, 1000, 3000}) {
        static int round = 0;
        const int signal = ++round == 2 ? SIGINT : SIGTERM;
        const int controller = ::posix_openpt(O_RDWR | O_NOCTTY);
        CHECK(controller >= 0 && ::grantpt(controller) == 0 && ::unlockpt(controller) == 0);
        const std::string port = ::ptsname(controller);
        const pid_t child = ::fork();
        if (child == 0) {
            {
                MachineOptions options;
                options.ports = [port] { return std::vector<PortInfo>{{port, "a controller"}}; };
                Studio studio(Server::physical(), options);
                kerfkite::http::Server server("127.0.0.1", 0);
                studio.device().connect(port);
                for (int i = 0; i < 1000 && studio.device().status().at("ready") != Json(true); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
                studio.device().start({"M3 S1000", "G1 X100 F100"});
                serve_until_told(studio, server);
            }
            std::_Exit(0);
        }
        // The least of a Grbl: it answers, and says that it runs. The first reset it is sent goes unheard once.
        std::string line;
        bool started = false, stopped = false;
        int unheard = round == 1 ? 1 : 0;
        const auto say = [&](const std::string &text) { CHECK(::write(controller, text.data(), text.size()) == static_cast<ssize_t>(text.size())); };
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (!stopped && std::chrono::steady_clock::now() < until) {
            pollfd waiting{controller, POLLIN, 0};
            char c = 0;
            if (::poll(&waiting, 1, 50) <= 0) continue;
            if (::read(controller, &c, 1) != 1) break;  // closed, and not a word before
            if (c == '\x18') {
                stopped = started && unheard-- <= 0;
                if (stopped) say("\r\nGrbl 1.1h ['$' for help]\r\n");
            } else if (c == '?') say(started ? "<Run|MPos:0,0,0>\n" : "<Idle|MPos:0,0,0>\n");
            else if (c != '\n') line += c;
            else {
                if (line == "$$") say("$30=1000\n$32=0\n");
                say("ok\n");
                if (std::exchange(line, std::string()) != "G1 X100 F100") continue;
                started = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
                ::kill(child, signal);
                if (again < 0) continue;
                std::this_thread::sleep_for(std::chrono::microseconds(again));
                ::kill(child, signal);
            }
        }
        CHECK(started && stopped);
        int status = -1;
        CHECK(::waitpid(child, &status, 0) == child);
        ::close(controller);
        CHECK(again >= 0 || (WIFEXITED(status) && WEXITSTATUS(status) == 0));  // the second may come when the machine has stopped
    }
    // Started to outlast its terminal, as nohup does, it stays when the terminal closes and still ends when told to.
    const pid_t child = ::fork();
    if (child == 0) {
        std::signal(SIGHUP, SIG_IGN);
        {
            Studio studio(Server::physical(), MachineOptions());
            kerfkite::http::Server server("127.0.0.1", 0);
            serve_until_told(studio, server);
        }
        std::_Exit(0);
    }
    int status = -1;
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    ::kill(child, SIGHUP);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(::waitpid(child, &status, WNOHANG) == 0);
    ::kill(child, SIGTERM);
    CHECK(::waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    // Started by the launcher, it ends when that is gone, killed perhaps: its input closes.
    int input[2];
    CHECK(::pipe(input) == 0);
    const pid_t started = ::fork();
    if (started == 0) {
        ::dup2(input[0], STDIN_FILENO);
        ::close(input[0]);
        ::close(input[1]);
        {
            Studio studio(Server::physical(), MachineOptions());
            kerfkite::http::Server server("127.0.0.1", 0);
            serve_until_told(studio, server, true);
        }
        std::_Exit(0);
    }
    ::close(input[0]);
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    CHECK(::waitpid(started, &status, WNOHANG) == 0);
    ::close(input[1]);
    CHECK(::waitpid(started, &status, 0) == started && WIFEXITED(status) && WEXITSTATUS(status) == 0);
}
#endif

void slow_start() {
    // A board whose bootloader takes longer than the driver waits: its "start" is its start, not an unexpected one.
    for (const double seconds : {1.0, 2.5, 6.0}) {
        emulated::MarlinSetup setup;
        setup.boot_seconds = seconds;
        MarlinBench m(setup);
        CHECK(m.until([&] { return m.status().at("ready") == Json(true); }, 20));
        CHECK(m.status().at("error").is_null() && !m.firmware.killed);
        m.machine->start({"G90", "G1 X10 F600"});
        CHECK(m.finished(20) && m.status().at("error").is_null() && std::fabs(m.firmware.at[0] - 10) < 1e-6);
    }
}

void half_a_line() {
    // The cable came out in the middle of a line, and the board has not restarted: the next line it reads begins with the
    // rest of that one.
    emulated::Clock clock;
    emulated::Marlin firmware(clock, emulated::MarlinSetup());
    Gate gate(firmware, clock);
    firmware.write("N1 G21*27\nN2 G1 X");
    const auto machine = marlin_machine(gate.options(true));
    machine->connect("FAKE");
    CHECK(gate.until([&] { return machine->status().at("ready") == Json(true); }, 10));
    CHECK(machine->status().at("error").is_null() && !firmware.killed && firmware.moved == 0);
    gate.open();
}

// Marlin on a line that spoils what is sent to it: a job is carried out line for line or given up, and a stop arrives.
void noisy_line() {
    int finished = 0;
    for (const int noise : {200000, 3000, 1000, 300, 100})
        for (int stop = 0; stop < 2; ++stop) {
            emulated::MarlinSetup setup;
            setup.noise = noise;
            MarlinBench m(setup);
            if (!m.until([&] { return m.status().at("ready") == Json(true) || !m.status().at("error").is_null(); }, 40)) continue;
            const size_t from = m.firmware.executed.size();
            const std::vector<std::string> lines = circle(400, 0.2, 1500);
            if (!refusal([&] { m.machine->start(lines); }).empty()) continue;
            if (stop) {
                m.pass(3);
                m.command("reset");
            }
            CHECK(m.finished(400));
            const bool whole = m.status().at("error").is_null();
            finished += whole;
            bool same = m.firmware.executed.size() - from <= lines.size() + 1;
            for (size_t i = from; i < m.firmware.executed.size() && same && i - from < lines.size(); ++i) same = m.firmware.executed[i] == lines[i - from];
            CHECK(same || !whole);
            if (whole) CHECK(m.firmware.executed.size() - from == lines.size() + 1);
            m.pass(1);
            const double stood = m.firmware.moved;
            m.pass(2);
            CHECK(m.firmware.moved == stood);
        }
    CHECK(finished >= 1);
}

// ---- in any order ---------------------------------------------------------------------------------------------

// Random jobs and commands at random moments, against what has to hold whatever happens: a job is carried out as it is
// or not at all from where it was stopped, nothing moves or turns after a stop or a fault, a job that is said to have
// ended has ended, and work zero is where it was set unless it is asked for again.
void any_order(unsigned seed) {
    std::mt19937 random(seed);
    const auto below = [&](int n) { return static_cast<int>(random() % static_cast<unsigned>(n)); };
    emulated::GrblSetup setup;
    setup.homing = below(2);
    setup.reports_homing = below(2);
    setup.homing_seconds = 1 + below(5);
    setup.latency = below(2) ? 0.001 : 0.006;
    setup.write_seconds = below(4) ? 0.02 : 0.3;
    GrblBench b(setup, below(4) != 0);
    b.until([&] { return b.status().at("ready") == Json(true); }, 10);
    std::vector<std::string> job;
    size_t from = 0;
    std::string did;
    Json notices;
    bool trouble = false;  // something has happened that may stop a job
    const auto wrong = [&](const char *what) {
        ++failures;
        std::fprintf(stderr, "any_order(%u): %s after%s\n", seed, what, did.substr(did.size() > 900 ? did.size() - 900 : 0).c_str());
        {
            Json now = b.status();
            std::fprintf(stderr, "   firmware %s spindle %d executed %zu+%zu job %zu\n   ", b.firmware.state().c_str(), int(b.firmware.spindle), from, b.firmware.executed.size() - from, job.size());
            for (const auto &item : now.items()) if (item.key() != "settings" && item.key() != "log") std::fprintf(stderr, "%s=%s ", std::string(item.key()).c_str(), item.value().dump().c_str());
            const Json &log = now.at("log");
            for (size_t i = log.size() > 25 ? log.size() - 25 : 0; i < log.size(); ++i) std::fprintf(stderr, "\n      %s", text(log[i]).c_str());
            std::fprintf(stderr, "\n");
        }
    };
    // Lets time pass; the end of a job, a stop and a hold are looked at when they come.
    const auto pass = [&](double seconds) {
        const double end = b.clock.now + seconds;
        while (b.clock.now < end) {
            b.pass(0.02);
            const Json now = b.status();
            if (now.at("active") == Json(false) && !job.empty()) {
                bool same = true;
                std::vector<std::string> bare;
                for (const std::string &line : job) {
                    bare.emplace_back();
                    for (const char c : line)
                        if (c != ' ') bare.back() += c;
                }
                const size_t count = b.firmware.executed.size() - from;
                for (size_t i = 0; i < count && same; ++i) same = i < bare.size() && b.firmware.executed[from + i] == bare[i];
                if (!same && text(now.at("error")).compare(0, 6, "error:") != 0) wrong("other lines than the job's");
                if (now.at("error").is_null() && now.at("notices") == notices) {
                    if (count != bare.size()) wrong("an unfinished job reported as finished");
                    if (b.firmware.state() == "Run" || b.firmware.state() == "Jog") wrong("moving at the end of a job");
                }
                job.clear();
            }
            if (!now.at("error").is_null()) {
                if (!std::exchange(trouble, true)) wrong("a fault without a cause");
                // A stop or a fault: at rest a moment later, however long the controller was deaf.
                b.pass(1.5);
                const double stood = b.firmware.moved;
                b.pass(0.5);
                if (b.firmware.moved != stood) wrong("moving after a stop");
                if (b.firmware.spindle) wrong("spindle on after a stop");
            } else if (text(now.at("state")) == "Hold" && did.compare(did.size() - 1, 1, "~") != 0) {
                const double stood = b.firmware.moved;
                b.pass(0.2);
                if (b.firmware.moved != stood && text(b.status().at("state")) == "Hold") wrong("moving in a hold");
            } else if (text(now.at("state")) == "Idle" && now.at("active") == Json(false) && now.at("ready") == Json(true) && now.at("position_lost") == Json(false) && !b.firmware.zero_holds()) {
                b.pass(0.5);  // what the controller does itself is known when it has said so
                if (b.status().at("error").is_null() && b.status().at("position_lost") == Json(false) && !b.firmware.zero_holds()) wrong("work zero moved unseen");
            }
        }
    };
    const auto start = [&](std::vector<std::string> lines, bool checked) {
        const std::string no = refusal([&] { checked ? b.machine->start_checked(lines) : b.machine->start(lines); });
        did += no.empty() ? " start" : " (start)";
        if (!no.empty()) return;
        job = std::move(lines);
        from = b.firmware.executed.size();
        notices = b.status().at("notices");
    };
    for (int step = 0; step < 40; ++step) {
        const auto ask = [&](const char *name, const Json &fields = Json::object()) {
            const std::string no = refusal([&] { b.command(name, fields); });
            did += std::string(" ") + (no.empty() ? name : "(" + std::string(name) + ")");
            return no.empty();
        };
        const Json now = b.status();
        trouble = !now.at("error").is_null() || (trouble && now.at("active") == Json(true));
        switch (below(18)) {
        case 0: case 1: case 2: case 3: {
            std::vector<std::string> lines = {"G21", "G90", "G94", "G54", "G1 F1500", "M3 S1000"};
            for (int i = 0, n = 1 + below(120); i < n; ++i) {
                const int kind = below(40);
                if (kind == 0) lines.push_back("G4 P0." + std::to_string(1 + below(9)));
                else if (kind < 4) lines.push_back("G10 L20 P1 Z0");
                else if (kind == 4) lines.push_back("M3 S" + std::to_string(500 + below(500)));
                else lines.push_back(point(below(3000) / 100.0, below(3000) / 100.0) + (kind < 10 ? " F" + std::to_string(600 + below(3000)) : ""));
            }
            if (below(12) == 0) lines.insert(lines.begin() + 6 + below(static_cast<int>(lines.size()) - 6), "G123"), trouble = true;
            if (below(4)) lines.push_back("M5");
            start(lines, below(5) == 0);
            break;
        }
        case 4: if (ask("jog", jog(below(2) ? "X" : "Y", below(2) ? 5 : -5, 300 + below(700)))) job.clear(); break;
        case 5: ask("hold"); break;
        case 6: ask("resume"); break;
        case 7: ask("hold"); pass(below(100) / 100.0); ask("resume"); break;
        case 8: trouble = true; ask("reset"); if (below(3) == 0) ask("reset"); break;
        case 9: ask(below(2) ? "home" : "unlock"); break;
        case 10: ask("zero"); break;
        case 11: did += " door"; b.firmware.open_door(true); pass(below(200) / 100.0); did += " closed"; b.firmware.open_door(false); pass(0.3); ask("resume"); break;
        case 12: if (below(3) == 0) did += " limit", trouble = true, b.firmware.hit_limit_switch(); break;
        case 13: { const char button = "!~\x18"[below(3)]; did += std::string(" button") + (button == '\x18' ? "X" : std::string(1, button)); b.firmware.press(button); trouble = trouble || button == '\x18'; break; }
        case 16: case 17: {
            const char *macros[] = {"G92 X0 Y0", "G92.1", "G43.1 Z7", "G49", "$100=81", "$27=2", "$23=1", "$3=1", "$130=310", "G10 L20 P1 Z0", "G55", "G91"};
            const char *macro = macros[below(12)];
            start({macro}, false);
            did += "<" + std::string(macro) + ">";
            break;
        }
        case 14: did += " probe"; b.firmware.surface = below(3) ? -2.0 : -500.0; trouble = true; start({"G21", "G91", "G38.2 Z-5 F300", "G10 L20 P1 Z0", "G0 Z2", "G90"}, true); break;
        default: break;
        }
        pass(0.05 + (below(20) ? below(3) ? below(100) / 100.0 : below(500) / 100.0 : 18));
    }
    if (b.firmware.overflow || b.firmware.lost) wrong("characters lost");
    // And from wherever that led, the machine can be brought back and does a job.
    b.firmware.open_door(false);
    did += " END";
    pass(3);
    if (b.status().at("error").is_null()) {
        if (text(b.status().at("state")) == "Alarm") refusal([&] { b.command("unlock"); });
        else refusal([&] { b.command("reset"); });
    }
    if (!b.until([&] { return b.status().at("recoverable") == Json(true); }, 15)) wrong("no way back");
    refusal([&] { b.command("unlock"); });
    if (b.state("Hold", 1) && !refusal([&] { b.command("resume"); }).empty()) wrong("a hold that cannot be resumed");
    if (!b.state("Idle", 10) || !b.finished(5)) wrong("not idle again");
    job.clear();
    start({"G21", "G90", "G1 X3 F1000", "G1 X5", "M5"}, false);
    if (job.empty()) wrong("no further job");
    pass(3);
    if (!job.empty()) wrong("the further job did not end");
}

}  // namespace

// With two numbers: only any_order, with the seeds from the first to the second.
int main(int argc, char **argv) {
    if (argc == 3) {
        for (int seed = std::atoi(argv[1]); seed <= std::atoi(argv[2]); ++seed) any_order(static_cast<unsigned>(seed));
        std::printf("%d failed\n", failures);
        return failures ? 1 : 0;
    }
    long_cuts();
    short_moves();
    memory_writes();
    holds();
    safety_door();
    homing();
    stops();
    stop_is_not_kept_waiting();
    home_from_the_phone();
    unheard_stop();
    refused_lines();
    limits();
    settings_that_move_the_zero();
    settings_changed_elsewhere();
#ifndef _WIN32
    one_program_a_port();
#endif
    asleep();
    probing();
    positions();
    lost_position();
    left_behind();
    held_at_the_machine();
    inches();
    temporary_zero();
    marlin_touch_plate();
    switched_off();
    silent_when_idle();
    homed_after_zero();
    tool_length();
    marlin_homes();
    stop_that_cannot_be_written();
    connect_in_a_job();
    marlin_dwell();
    first_reason();
    named_reasons();
    back_from_a_stop();
    opened_while_resuming();
    held_while_resuming();
    tool_change();
    other_coordinates();
    hold_of_a_locked_machine();
    unheard_hold();
#ifndef _WIN32
    told_to_end();
#endif
    left_turning();
    cable_pulled();
    held_while_connecting();
    slow_start();
    half_a_line();
    noisy_line();
    for (unsigned seed = 1; seed <= 25; ++seed) any_order(seed);
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
