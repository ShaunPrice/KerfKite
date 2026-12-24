// Emulated controllers for the transports' tests: links that behave as Grbl 1.1 and Marlin do, rather than
// replaying a list of replies. They keep a planner of moves that take time, withhold "ok" while they wait for it,
// print their banner after a reset, start in Alarm when homing is enabled, say nothing while they home and lose
// characters while they write a setting. What each does, and when, was read from the firmwares' sources (Grbl
// 1.1h protocol.c, system.c, motion_control.c, limits.c, report.c, serial.c; Marlin 2.1 gcode.cpp, queue.cpp).
//
// Time is virtual. The transport's loop drives it: reading from the link and pausing advance the clock, so a job
// of minutes is tested in milliseconds and every run gives the same result.
#ifndef KERFKITE_TESTS_FIRMWARE_EMULATOR_HPP
#define KERFKITE_TESTS_FIRMWARE_EMULATOR_HPP

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "serial_port.hpp"

namespace emulated {

// The virtual clock, read by the transport on any thread and moved by its loop only.
struct Clock {
    std::atomic<double> now{100.0};
};

// A serial line of 115200 baud with the adapter's delay each way.
class Wire {
public:
    explicit Wire(double latency) : latency_(latency) {}
    void send(double now, const std::string &bytes) {
        for (const char c : bytes) {
            last_ = std::max(last_, now + latency_) + 10.0 / 115200;
            queue_.emplace_back(last_, c);
        }
    }
    void clear() { queue_.clear(); }
    bool take(double now, char &c) {
        if (queue_.empty() || queue_.front().first > now) return false;
        c = queue_.front().second;
        queue_.pop_front();
        return true;
    }

private:
    double latency_, last_ = 0;
    std::deque<std::pair<double, char>> queue_;
};

// What both firmwares share: the clock, the wires, and a planner of moves that take time.
// A number that the transport's thread changes and a test's thread looks at meanwhile.
template <class T> class Seen {
public:
    Seen(T value = 0) : value_(value) {}
    operator T() const { return value_; }
    Seen &operator=(T value) { return value_ = value, *this; }
    Seen &operator+=(T more) { return *this = *this + more; }
    Seen &operator++() { return *this += 1; }

private:
    std::atomic<T> value_;
};

class Firmware {
public:
    Firmware(Clock &clock, double latency, size_t blocks) : clock_(clock), in_(latency), out_(latency), blocks_(blocks) {}
    virtual ~Firmware() = default;

    void write(const std::string &bytes) {
        std::lock_guard<std::mutex> hold(m_);
        in_.send(clock_.now, bytes);
        ++writes_;
    }
    // Reads as a port does: a line, or after wait seconds without one what there is of it.
    std::string readline(double wait) {
        std::lock_guard<std::mutex> hold(m_);
        const double until = clock_.now + wait;
        for (;;) {
            run(clock_.now);
            char c;
            while (out_.take(clock_.now, c)) {
                partial_ += c;
                if (c == '\n') return std::exchange(partial_, std::string());
            }
            if (clock_.now >= until) return std::exchange(partial_, std::string());
            clock_.now = clock_.now + kStep;
        }
    }
    double where(int axis) {
        std::lock_guard<std::mutex> hold(m_);
        return at[axis];
    }
    void pause(double seconds) {
        std::lock_guard<std::mutex> hold(m_);
        clock_.now = clock_.now + seconds;
        run(clock_.now);
    }

    // What happened, for the tests.
    std::vector<std::string> executed;  // the lines carried out, in order
    Seen<int> resets;                   // soft resets, or M112
    long overflow = 0;                  // characters that arrived with the receive buffer full
    long lost = 0;                      // characters that arrived while a setting was being written
    int starved = 0;                    // times the planner ran out of moves in the middle of a run of them
    double starved_for = 0;             // seconds the machine stood still for that
    size_t fullest = 0;                 // most characters the receive buffer held
    double at[3] = {0, 0, 0};           // machine position; where() while it moves
    Seen<double> moved;                 // millimetres travelled

protected:
    static constexpr double kStep = 0.0005;
    struct Move {
        double left, speed, to[3];
        bool jog;
    };

    virtual void step(double now) = 0;
    void run(double now) {
        if (time_ == 0) time_ = now;
        while (time_ + kStep <= now + 1e-12) {
            time_ += kStep;
            step(time_);
        }
    }
    void reply(const std::string &line) { out_.send(time_, line + "\r\n"); }

    // Travels along the planned moves for one step.
    void travel() {
        double seconds = kStep;
        while (seconds > 1e-12 && !plan_.empty()) {
            Move &m = plan_.front();
            const double can = m.speed * seconds;
            if (can < m.left) {
                const double part = can / m.left;
                for (int k = 0; k < 3; ++k) at[k] += (m.to[k] - at[k]) * part;
                m.left -= can;
                moved += can;
                return;
            }
            seconds -= m.speed > 0 ? m.left / m.speed : seconds;
            moved += m.left;
            for (int k = 0; k < 3; ++k) at[k] = m.to[k];
            plan_.pop_front();
        }
    }
    // A move is planned: did the machine stand still waiting for it?
    void planned() {
        if (waiting_since_) {
            ++starved;
            starved_for += time_ - *waiting_since_;
            waiting_since_.reset();
        }
    }

    Clock &clock_;
    Wire in_, out_;
    size_t blocks_;
    double time_ = 0;
    std::deque<Move> plan_;
    std::optional<double> waiting_since_;
    std::string partial_;
    std::mutex m_;
    long writes_ = 0;
};

// The number that starts at i, which moves past it; as firmware reads one: "0X72" of "G0X72" is a 0, not a hexadecimal.
inline std::optional<double> number_at(const std::string &line, size_t &i) {
    const size_t end = std::min(line.find_first_not_of("+-.0123456789", i), line.size());
    const std::string text = line.substr(i, end - i);
    char *stop = nullptr;
    const double value = std::strtod(text.c_str(), &stop);
    if (stop == text.c_str()) return std::nullopt;
    i = end;
    return value;
}

inline std::map<char, double> words(const std::string &line) {
    std::map<char, double> out;
    for (size_t i = 0; i < line.size();) {
        const char letter = line[i++];
        if (letter < 'A' || letter > 'Z') continue;
        if (const std::optional<double> value = number_at(line, i)) out[letter] = *value;
    }
    return out;
}

// Every G and M number of a line (a map keeps one value to a letter).
inline std::vector<double> codes(const std::string &line, char letter) {
    std::vector<double> out;
    for (size_t i = 0; i < line.size();)
        if (line[i++] == letter) out.push_back(number_at(line, i).value_or(0));
    return out;
}

// ---- Grbl 1.1 -------------------------------------------------------------------------------------------------

struct GrblSetup {
    bool homing = false;          // $22=1: starts in Alarm
    bool soft_limits = false;     // $20=1
    double travel[3] = {300, 200, 60};
    double homing_seconds = 20;   // how long the homing cycle takes; '?' is not answered meanwhile
    bool reports_homing = false;  // grblHAL and FluidNC answer '?' with <Home> while they home
    size_t rx = 128, blocks = 15;
    double latency = 0.001;       // the USB adapter's, each way
    double line_seconds = 0.001;  // to read and plan one line
    double write_seconds = 0.02;  // to write its EEPROM, deaf to the serial port
    bool options = true;          // answers $I with [OPT:...]
    double max_speed = 5000 / 60.0;
    bool restarts = true;         // resets itself after restoring its settings, as Grbl does
    bool rotary = false;          // a fourth axis, A, in its reports and settings
    bool changes_tools = false;   // grblHAL: M6 waits in the state "Tool" for a cycle start
    std::vector<std::string> banner = {"", "Grbl 1.1h ['$' for help]"};
};

class Grbl : public Firmware {
public:
    Grbl(Clock &clock, GrblSetup setup) : Firmware(clock, setup.latency, setup.blocks), setup_(std::move(setup)) {
        if (setup_.homing) state_ = "Alarm";
    }
    void hit_limit_switch() {  // from a test's thread between steps
        std::lock_guard<std::mutex> hold(m_);
        limit_ = true;
    }
    // Switched off and on again with nobody connected: it counts from where it stands.
    void lose_power() {
        std::lock_guard<std::mutex> hold(m_);
        for (double &axis : at) axis = 0;
        slips();
        writing_until_ = 0;
        state_ = setup_.homing ? "Alarm" : "Idle";
        boot();
        out_.clear();
        partial_.clear();
    }
    // Its next reports do not say where work zero is: a few of them, as between two that do, or none.
    void keeps_offset_back(int reports) {
        std::lock_guard<std::mutex> hold(m_);
        wco_ = reports;
    }
    void press_emergency_stop() {  // of a grblHAL
        std::lock_guard<std::mutex> hold(m_);
        alarm(10);
    }
    void open_door(bool open) {
        std::lock_guard<std::mutex> hold(m_);
        if (open) door_ = true, door_opened_ = true;
        else door_ = false;
    }
    bool deaf() {
        std::lock_guard<std::mutex> hold(m_);
        return time_ < writing_until_;
    }
    std::string state() {
        std::lock_guard<std::mutex> hold(m_);
        return state_;
    }
    // A button on the machine, wired to the controller: '!' feed hold, '~' cycle start, '\x18' reset.
    void press(char button) {
        std::lock_guard<std::mutex> hold(m_);
        pressed_ += button;
    }
    Seen<bool> spindle = false;
    Seen<bool> without_power = false;  // while its USB chip, fed by the computer, keeps the port open
    double offset[3] = {0, 0, 0};  // G54
    double shift[3] = {0, 0, 0};   // G92, which a reset forgets
    double length = 0;             // G43.1, the same
    double angle = 0, seam = 0;    // the fourth axis, and its G54
    // Whether the work zero of a job is where it was last set, on X, Y and Z: the machine still counts from where it did,
    // and nothing that is forgotten was in it. A tool length given since is meant to be taken into account.
    bool zero_holds() {
        std::lock_guard<std::mutex> hold(m_);
        for (int k = 0; k < 3; ++k)
            if (zero_frame_[k] != frame_[k] || std::fabs(offset[k] + shift[k] - zero_at_[k]) > 1e-6) return false;
        return length_since_ || length == zero_length_;
    }
    Seen<int> resumes;             // cycle starts, which may move a machine that parks its cutter
    int unheard = 0;               // resets that arrived while it was deaf

private:
    enum class Wait { None, Room, Sync, Dwell, Probe, Home, Critical, Tool };

    void boot() {
        rx_.clear();
        line_.clear();
        plan_.clear();
        waiting_since_.reset();
        wait_ = Wait::None;
        relative_ = inches_ = inverse_ = false;
        system_ = 0;
        for (double &axis : shift) axis = 0;
        length = 0;
        length_since_ = false;
        spindle = false;
        held_ = stopping_ = cancel_ = false;
        door_opened_ = door_;  // still open: it holds again at once
        for (const std::string &row : setup_.banner) reply(row);
        if (state_ != "Alarm") state_ = "Idle";
        else reply("[MSG:'$H'|'$X' to unlock]");
    }

    void soft_reset() {
        ++resets;
        // mc_reset: killed steppers lose their position, and that is an alarm.
        const bool moving = state_ == "Run" || state_ == "Jog" || state_ == "Home" || stopping_;
        if (moving) {
            slips();
            reply(state_ == "Home" ? "ALARM:6" : "ALARM:3");
            state_ = "Alarm";
        } else if (state_ == "Hold" || state_ == "Door" || state_ == "Tool") {
            state_ = "Idle";
        }
        boot();
    }

    void alarm(int number) {
        reply("ALARM:" + std::to_string(number));
        state_ = "Alarm";
        plan_.clear();
        waiting_since_.reset();
        if (number == 1 || number == 2) {
            reply("[MSG:Reset to continue]");
            wait_ = Wait::Critical;
        } else {
            wait_ = Wait::None;
        }
    }

    void status() {
        std::string name = state_;
        if (state_ == "Hold") name = stopping_ ? "Hold:1" : "Hold:0";
        if (state_ == "Door") name = stopping_ ? "Door:2" : door_ ? "Door:1" : "Door:0";
        char text[200];
        const bool work = setting(10, 1) == 0;  // $10=0: the position in work coordinates
        std::snprintf(text, sizeof text, "<%s|%s:%s%s|Bf:%zu,%zu|FS:0,0%s>", name.c_str(), work ? "WPos" : "MPos",
                      (work ? place(at[0] - origin(0), at[1] - origin(1), at[2] - origin(2)) : place(at[0], at[1], at[2])).c_str(), fourth(work ? angle - seam : angle).c_str(), blocks_ - plan_.size(),
                      setup_.rx - rx_.size(),
                      wco_-- == 0 ? wco_text().c_str() : "");
        if (wco_ < 0) wco_ = 10;
        reply(text);
    }
    std::string wco_text() const {
        return "|WCO:" + place(origin(0), origin(1), origin(2)) + fourth(seam);
    }
    // A position as it is reported: in inches, to four places, where $13=1 asks for them.
    std::string place(double x, double y, double z) const {
        const bool inches = setting(13, 0) != 0;
        const double unit = inches ? 25.4 : 1;
        char text[80];
        std::snprintf(text, sizeof text, inches ? "%.4f,%.4f,%.4f" : "%.3f,%.3f,%.3f", x / unit, y / unit, z / unit);
        return text;
    }
    // Where the zero of the work coordinates in use is.
    double origin(int k) const { return (system_ ? others_[system_ - 1][k] : offset[k]) + shift[k] + (k == 2 ? length : 0); }
    std::string fourth(double value) const {
        if (!setup_.rotary) return std::string();
        char text[40];
        std::snprintf(text, sizeof text, ",%.3f", value);
        return text;
    }
    double setting(int number, double otherwise) const { return written.count(number) ? written.at(number) : otherwise; }

    // The characters that are carried out as they arrive, and never reach the receive buffer.
    bool realtime(char c, double now) {
        if (c == '\x18') {
            soft_reset();
        } else if (c == '?') {
            asked_ = true;
        } else if (c == '!') {
            if (state_ == "Run") state_ = "Hold", stopping_ = true, stopped_at_ = now + 0.1;
            else if (state_ == "Jog") cancel_ = true;
            else if (state_ == "Idle") state_ = "Hold", stopping_ = false;
            else if (state_ == "Home") held_ = true;  // Grbl looks at it when it has finished
        } else if (c == '~') {
            ++resumes;
            if (state_ == "Tool") state_ = "Idle";
            else if (state_ == "Hold" && !stopping_) state_ = plan_.empty() ? "Idle" : "Run";
            else if (state_ == "Door" && !stopping_ && !door_) door_opened_ = false, state_ = plan_.empty() ? "Idle" : "Run";
        } else {
            return false;
        }
        return true;
    }

    void step(double now) override {
        if (!booted_) {
            booted_ = true;
            boot();
        }
        if (without_power) {
            for (char c; in_.take(now, c);) {
            }
            return;
        }
        for (const char button : std::exchange(pressed_, std::string())) realtime(button, now);
        char c;
        while (in_.take(now, c)) {
            if (now < writing_until_) {
                // Interrupts are off while the EEPROM is written: not even a reset is heard.
                if (c == '\x18') ++unheard;
                else if (c != '?' && c != '!' && c != '~') ++lost;
                continue;
            }
            if (realtime(c, now)) continue;
            if (rx_.size() >= setup_.rx) {
                ++overflow;
                continue;
            }
            rx_ += c;
            fullest = std::max(fullest, rx_.size());
        }
        if (std::exchange(limit_, false) && state_ != "Alarm" && state_ != "Home") alarm(1), slips();
        if (door_opened_ && door_ && state_ != "Door" && state_ != "Alarm") {
            stopping_ = state_ == "Run";
            stopped_at_ = now + 0.1;
            state_ = "Door";
        }
        if (stopping_ && now >= stopped_at_) stopping_ = false;
        if (cancel_) {
            cancel_ = false;
            plan_.clear();
            state_ = "Idle";
        }
        if (wait_ == Wait::Critical) return;  // nothing but a reset is answered
        if (wait_ == Wait::Home) {
            if (setup_.reports_homing && asked_) asked_ = false, status();
            if (now < until_) return;
            // At a switch it counts from the pull-off, and from the far end of its travel when that is where the switch is.
            for (int k = 0; k < 3; ++k) {
                at[k] = (k == 2 ? setup_.travel[2] : 0) - (setting(27, 1) - 1);
                if (static_cast<int>(setting(23, 0)) >> k & 1) at[k] -= setting(130 + k, setup_.travel[k]) - setup_.travel[k];
            }
            for (int k = 0; k < 3; ++k) frame_[k] = switches_[k];
            state_ = std::exchange(held_, false) ? "Hold" : "Idle";
            wait_ = Wait::None;
            executed.push_back(current_);
            reply("ok");
            return;
        }
        if (asked_) {
            asked_ = false;
            status();
        }
        if (state_ == "Hold" || state_ == "Door" || state_ == "Tool") return;  // the main loop stands in the suspend loop
        if (state_ == "Run" || state_ == "Jog") {
            const bool any = !plan_.empty();
            travel();
            if (plan_.empty()) {
                if (any && state_ == "Run" && wait_ == Wait::None) waiting_since_ = now;
                state_ = "Idle";
            }
        }
        switch (wait_) {
        case Wait::Room:
            if (plan_.size() >= blocks_) return;
            wait_ = Wait::None;
            plan(false);
            done();
            return;
        case Wait::Sync:
            if (!plan_.empty()) return;
            wait_ = Wait::None;
            synced();
            return;
        case Wait::Tool:
            wait_ = Wait::None;
            done();
            return;
        case Wait::Dwell:  // or the EEPROM being written, which ends before the acknowledgement
            if (now < until_) return;
            wait_ = Wait::None;
            done();
            return;
        case Wait::Probe:
            if (!plan_.empty()) return;
            wait_ = Wait::None;
            if (!touches_) {
                alarm(5);
                return;
            }
            {
                reply("[PRB:" + place(at[0], at[1], at[2]) + ":1]");
            }
            done();
            return;
        default: break;
        }
        if (now < free_at_) return;
        const size_t end = rx_.find('\n');
        if (end == std::string::npos) {
            start();  // nothing more to read: carry out what is planned
            return;
        }
        // More is waiting: Grbl starts moving when the planner is full or the buffer is empty.
        current_ = rx_.substr(0, end);
        rx_.erase(0, end + 1);
        free_at_ = now + setup_.line_seconds;
        execute();
        if (plan_.size() >= blocks_) start();
    }

    void start() {
        if (!plan_.empty() && state_ == "Idle") state_ = plan_.front().jog ? "Jog" : "Run";
    }
    void done() {
        executed.push_back(current_);
        reply("ok");
    }
    void slips() {
        for (int &axis : frame_) axis = ++frames_;
    }
    void zeroed(const std::map<char, double> &w) {
        for (int k = 0; k < 3; ++k)
            if (w.count("XYZ"[k])) zero_frame_[k] = frame_[k], zero_at_[k] = offset[k] + shift[k];
        if (w.count('Z')) zero_length_ = length, length_since_ = false;
    }
    void refuse(int number) { reply("error:" + std::to_string(number)); }
    void wait_for_moves() {
        waiting_since_.reset();  // a stop the program asked for
        start();
        wait_ = Wait::Sync;
    }

    void execute() {
        std::string line;
        char comment = 0;  // as Grbl leaves them out: (...) and what follows a ;
        for (const char c : current_) {
            if (comment) comment = comment == '(' && c == ')' ? 0 : comment;
            else if (c == '(' || c == ';') comment = c;
            else if (c > ' ') line += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        current_ = line;
        if (line.empty()) {
            reply("ok");
            return;
        }
        if (line[0] == '$') {
            system_line(line);
            return;
        }
        if (state_ == "Alarm" || state_ == "Jog") {
            refuse(9);
            return;
        }
        for (const double g : codes(line, 'G')) {
            if (g == 91) relative_ = true;
            if (g == 90) relative_ = false;
            if (g == 20) inches_ = true;
            if (g == 21) inches_ = false;
            if (g == 93) inverse_ = true;
            if (g == 94) inverse_ = false;
            if (g >= 54 && g <= 59) system_ = static_cast<int>(g) - 54;
        }
        const std::map<char, double> w = words(line);
        for (const double g : codes(line, 'G')) {
            if (g == 43.1 || g == 49) {
                length = g == 49 || !w.count('Z') ? 0 : w.at('Z') * unit();
                length_since_ = g != 49;
                done();
                return;
            }
            if (g == 0 || g == 1) motion_ = static_cast<int>(g);
            if (g == 38.2) {
                wait_for_moves();
                return;
            }
            if (g == 4 || g == 10 || g == 92) {
                wait_for_moves();
                return;
            }
            if (g > 99) {
                refuse(20);
                return;
            }
        }
        if (!codes(line, 'M').empty()) {
            wait_for_moves();
            return;
        }
        if (w.count('F')) feed_ = w.at('F') * unit() / 60;
        if (w.count('X') || w.count('Y') || w.count('Z')) {
            if (motion_ == 1 && feed_ <= 0) {
                refuse(22);
                return;
            }
            if (!target(w)) {
                alarm(2);
                return;
            }
            if (plan_.size() >= blocks_) {
                start();
                wait_ = Wait::Room;
                return;
            }
            plan(false);
        }
        done();
    }

    // The buffered moves are finished: what waited for them.
    void synced() {
        const std::map<char, double> w = words(current_);
        const std::vector<double> g = codes(current_, 'G'), m = codes(current_, 'M');
        for (const double code : g) {
            if (code == 4) {
                until_ = time_ + (w.count('P') ? w.at('P') : 0);
                wait_ = Wait::Dwell;
                return;
            }
            if (code == 10) {
                for (int k = 0; k < 3; ++k)
                    if (w.count("XYZ"[k])) offset[k] = at[k] - shift[k] - (k == 2 ? length : 0) - w.at("XYZ"[k]) * unit();
                if (w.count('A')) seam = angle - w.at('A');
                zeroed(w);
                writing_until_ = until_ = time_ + setup_.write_seconds;  // the coordinate system goes to the EEPROM
                wait_ = Wait::Dwell;
                return;
            }
            if (code == 92)
                for (int k = 0; k < 3; ++k)
                    if (w.count("XYZ"[k])) shift[k] += at[k] - origin(k) - w.at("XYZ"[k]) * unit();
            if (code == 92) zeroed(w);
            if (code == 38.2) {
                if (w.count('F')) feed_ = w.at('F') * unit() / 60;
                motion_ = 1;
                target(w);
                touches_ = false;
                if (surface && target_[2] < *surface) {
                    target_[2] = *surface;
                    touches_ = true;
                }
                plan(false);
                start();
                wait_ = Wait::Probe;
                return;
            }
        }
        if (setup_.changes_tools && std::find(m.begin(), m.end(), 6) != m.end()) {
            state_ = "Tool";
            wait_ = Wait::Tool;
            return;
        }
        for (const double code : m) spindle = code == 3 || code == 4 ? true : code == 5 ? false : bool(spindle);
        if (w.count('F')) feed_ = w.at('F') * unit() / 60;
        if (w.count('X') || w.count('Y') || w.count('Z')) {
            bool moves = true;
            for (const double code : g) moves = moves && code != 10 && code != 92;
            if (moves && target(w)) plan(false);
        }
        done();
    }

    void system_line(const std::string &line) {
        if (line == "$$") {
            if (state_ == "Run") {
                refuse(8);
                return;
            }
            const std::vector<std::pair<int, double>> rows = {{20, setup_.soft_limits ? 1.0 : 0.0}, {21, 0.0}, {22, setup_.homing ? 1.0 : 0.0},
                {30, 1000.0}, {32, laser}, {100, 80.0}, {101, 80.0}, {102, 400.0}, {110, 5000.0}, {111, 5000.0}, {112, 800.0},
                {130, setup_.travel[0]}, {131, setup_.travel[1]}, {132, setup_.travel[2]}};
            std::map<int, double> all(rows.begin(), rows.end());
            all[3] = 0, all[23] = 0, all[27] = 1;
            if (setup_.rotary) all[103] = 100;
            for (const auto &row : written) all[row.first] = row.second;
            for (const auto &row : all) {
                char text[60];
                std::snprintf(text, sizeof text, "$%d=%.3f", row.first, row.second);
                reply(text);
            }
            for (const std::string &row : by_name) reply(row);
            reply("ok");
        } else if (line == "$I") {
            if (state_ != "Idle" && state_ != "Alarm") {
                refuse(8);
                return;
            }
            reply("[VER:1.1h.20190825:]");
            if (setup_.options) reply("[OPT:V," + std::to_string(blocks_) + "," + std::to_string(setup_.rx) + "]");
            reply("ok");
        } else if (line == "$X") {
            if (state_ == "Alarm") {
                reply("[MSG:Caution: Unlocked]");
                state_ = "Idle";
            }
            executed.push_back(line);
            reply("ok");
        } else if (line == "$H") {
            if (state_ != "Idle" && state_ != "Alarm") {
                refuse(8);
                return;
            }
            if (!setup_.homing) {
                refuse(5);
                return;
            }
            state_ = "Home";
            wait_ = Wait::Home;
            until_ = time_ + setup_.homing_seconds;
        } else if (line.compare(0, 3, "$J=") == 0) {
            if (state_ != "Idle" && state_ != "Jog") {
                refuse(8);
                return;
            }
            const std::map<char, double> w = words(line.substr(3));
            // A jog's modes and feed are its own.
            const bool was = relative_, inches = inches_, inverse = inverse_;
            for (const double g : codes(line, 'G')) {
                relative_ = g == 91 ? true : g == 90 ? false : relative_;
                inches_ = g == 20 ? true : g == 21 ? false : inches_;
            }
            inverse_ = false;
            const double feed = feed_;
            feed_ = w.count('F') ? w.at('F') * unit() / 60 : 0;
            motion_ = 1;
            const bool inside = target(w);
            if (inside) plan(true), start();
            relative_ = was;
            inches_ = inches;
            inverse_ = inverse;
            feed_ = feed;
            if (!inside) {
                refuse(15);
                return;
            }
            done();
        } else if (line == "$RST=$") {
            if (state_ != "Idle" && state_ != "Alarm") {
                refuse(8);
                return;
            }
            slips();
            for (int &axis : switches_) axis = ++frames_;
            for (int k = 0; k < 3; ++k) at[k] *= setting(100 + k, k == 2 ? 400 : 80) / (k == 2 ? 400 : 80);
            written.clear();
            executed.push_back(line);
            reply("[MSG:Restoring defaults]");
            reply("ok");
            if (setup_.restarts) boot();
        } else if (line.find('=') != std::string::npos) {
            if (state_ != "Idle" && state_ != "Alarm") {
                refuse(8);
                return;
            }
            if (named && std::atoi(line.c_str() + 1) == 0) {
                done();
                return;
            }
            const int number = std::atoi(line.c_str() + 1);
            const double value = std::atof(line.c_str() + line.find('=') + 1);
            // The position is kept in steps: with another size of step it reads otherwise, though nothing has moved.
            if (number >= 100 && number <= 102) at[number - 100] *= (written.count(number) ? written.at(number) : number == 102 ? 400 : 80) / value;
            for (int k = 0; k < 3; ++k) {
                const bool far = static_cast<int>(setting(23, 0)) >> k & 1;  // stands at the end of its travel after homing
                const bool steps = number == 100 + k && value != setting(number, k == 2 ? 400 : 80), travel = number == 130 + k && value != setting(number, setup_.travel[k]);
                const bool turned = (number == 3 || number == 23) && (static_cast<int>(value) ^ static_cast<int>(setting(number, 0))) >> k & 1;
                if (steps) zero_frame_[k] = 0;
                if ((steps && far) || (turned && number == 3)) frame_[k] = ++frames_;
                if ((far && (steps || travel)) || turned || (number == 27 && value != setting(27, 1))) switches_[k] = ++frames_;
            }
            if (number == 103) angle *= setting(103, 100) / value;
            if (number == 32) laser = value;
            else written[number] = value;
            writing_until_ = until_ = time_ + setup_.write_seconds;
            wait_ = Wait::Dwell;
        } else {
            refuse(3);
        }
    }

    double unit() const { return inches_ ? 25.4 : 1; }

    // The machine position a line's words lead to; false outside the soft limits.
    bool target(const std::map<char, double> &w) {
        for (int k = 0; k < 3; ++k) {
            const double from = plan_.empty() ? at[k] : plan_.back().to[k];
            const auto word = w.find("XYZ"[k]);
            target_[k] = word == w.end() ? from : word->second * unit() + (relative_ ? from : origin(k));
        }
        if (setup_.soft_limits)
            for (int k = 0; k < 3; ++k)
                if (target_[k] < -1e-6 || target_[k] > setup_.travel[k] + 1e-6) return false;
        return true;
    }
    void plan(bool jog) {
        planned();
        Move m{};
        double length = 0;
        for (int k = 0; k < 3; ++k) {
            const double from = plan_.empty() ? at[k] : plan_.back().to[k];
            m.to[k] = target_[k];
            length += (target_[k] - from) * (target_[k] - from);
        }
        m.left = std::sqrt(length);
        m.speed = motion_ == 0 ? setup_.max_speed : std::min(inverse_ ? feed_ / unit() * std::sqrt(length) : feed_, setup_.max_speed);
        m.jog = jog;
        if (m.left > 1e-9) plan_.push_back(m);
    }

public:
    std::optional<double> surface;  // machine Z at which a probe touches
    double laser = 0;               // $32
    std::vector<std::string> by_name;  // settings it reports by a name, after the numbered ones
    bool named = false;             // takes settings by a name, as FluidNC and Grbl_ESP32 do
    std::map<int, double> written;  // the other settings written to it

private:
    GrblSetup setup_;
    std::string state_ = "Idle", rx_, line_, current_;
    Wait wait_ = Wait::None;
    std::string pressed_;
    int system_ = 0;                // G54 to G59
    double others_[5][3] = {};      // G55 to G59
    bool inches_ = false, inverse_ = false;
    bool booted_ = false, asked_ = false, relative_ = false, held_ = false, stopping_ = false, cancel_ = false, limit_ = false;
    bool door_ = false, door_opened_ = false, touches_ = false;
    int motion_ = 0, wco_ = 0;
    // What the machine counts from: a number of its own each time that is somewhere else. switches_: the one homing gives, and in
    // which the zero it keeps was set.
    int frames_ = 2, frame_[3] = {1, 1, 1}, switches_[3] = {2, 2, 2}, zero_frame_[3] = {2, 2, 2};
    double zero_at_[3] = {0, 0, 0}, zero_length_ = 0;
    bool length_since_ = false;
    double feed_ = 0, until_ = 0, free_at_ = 0, stopped_at_ = 0, writing_until_ = 0, target_[3] = {0, 0, 0};
};

// ---- Marlin 2.1 -----------------------------------------------------------------------------------------------

struct MarlinSetup {
    double homing_seconds = 40, latency = 0.001, keepalive = 2, line_seconds = 0.0005;
    size_t blocks = 16;
    double boot_seconds = 0;  // its bootloader, before it says "start"; what is sent to it until then is lost
    bool has_spindle = true;  // built with M3 to M5
    int noise = 0;  // of so many characters sent to it, one arrives wrong or not at all
};

class Marlin : public Firmware {
public:
    Marlin(Clock &clock, MarlinSetup setup) : Firmware(clock, setup.latency, setup.blocks), setup_(setup) {}
    bool killed = false;
    Seen<bool> spindle = false;
    double origin[3] = {0, 0, 0};  // what G92 has set, until it homes
    std::map<char, double> steps = {{'X', 80}, {'Y', 80}, {'Z', 400}, {'A', 100}, {'E', 93}};  // M92

private:
    void step(double now) override {
        if (killed) return;
        char c;
        if (setup_.boot_seconds > 0) {
            if (!boots_until_) boots_until_ = now + setup_.boot_seconds;
            if (now < *boots_until_) {
                while (in_.take(now, c)) {
                }
                return;
            }
            setup_.boot_seconds = 0;
            reply("start");
        }
        while (in_.take(now, c)) {
            if (setup_.noise && random_() % static_cast<unsigned>(setup_.noise) == 0) {
                if (random_() % 2) continue;
                c = static_cast<char>(' ' + random_() % 90);
            }
            if (c != '\n') {
                line_ += c;
                continue;
            }
            if (line_.empty()) continue;
            // The emergency parser is off, as it is by default: M112 is seen when its line is read.
            if (line_ == "M112") {
                killed = true;
                ++resets;
                plan_.clear();
                reply("Error:Printer halted. kill() called!");
                return;
            }
            const std::string wrong = misread();
            if (wrong.empty()) {
                queue_.push_back(line_);
            } else {
                // flush_and_request_resend: the ok is not an answer to the line.
                reply("Error:" + wrong + ", Last Line: " + std::to_string(last_));
                reply("Resend: " + std::to_string(last_ + 1));
                reply("ok");
            }
            line_.clear();
        }
        const bool any = !plan_.empty();
        travel();
        if (any && plan_.empty() && busy_ == 0) waiting_since_ = now;
        if (busy_) {
            const bool over = busy_ == 1 ? plan_.size() < blocks_ : busy_ == 2 ? plan_.empty() : now >= until_;
            if (!over) {
                if (setup_.keepalive > 0 && now >= next_busy_) {
                    reply("echo:busy: processing");
                    next_busy_ = now + setup_.keepalive;
                }
                return;
            }
            const int was = std::exchange(busy_, 0);
            if (was == 3)
                for (int k = 0; k < 3; ++k) at[k] = origin[k] = 0;
            if (was == 1) plan();
            if (was == 2 && !plan_.empty()) return;
            executed.push_back(current_);
            reply("ok");
            return;
        }
        if (queue_.empty() || now < free_at_) return;
        free_at_ = now + setup_.line_seconds;
        std::string line = queue_.front();
        queue_.pop_front();
        const size_t star = line.find('*');
        if (star != std::string::npos) line.erase(star);
        if (!line.empty() && line[0] == 'N') line = line.substr(line.find(' ') + 1);
        current_ = line;
        next_busy_ = now + setup_.keepalive;
        const std::map<char, double> w = words(line);
        if (line.compare(0, 4, "M502") == 0) steps = Marlin(clock_, setup_).steps;
        if (line.compare(0, 3, "M92") == 0)
            for (auto &axis : steps)
                if (w.count(axis.first)) axis.second = w.at(axis.first);
        if (line == "M503") {
            std::string row = "echo:  M92";
            for (const char axis : std::string("XYZAE")) {
                char text[40];
                std::snprintf(text, sizeof text, " %c%.2f", axis, steps.at(axis));
                row += text;
            }
            reply(row);
        }
        if (!setup_.has_spindle && (line.compare(0, 2, "M3") == 0 || line == "M5")) reply("echo:Unknown command: \"" + line + "\"");
        else if (line.compare(0, 2, "M3") == 0 || line == "M5") spindle = line != "M5";
        if (line == "G90" || line == "G91") relative_ = line == "G91";
        if (line.compare(0, 3, "G92") == 0)
            for (int k = 0; k < 3; ++k)
                if (w.count("XYZ"[k])) origin[k] = (plan_.empty() ? at[k] : plan_.back().to[k]) - w.at("XYZ"[k]);
        if (line.compare(0, 3, "G28") == 0) {
            busy_ = 3;
            until_ = now + setup_.homing_seconds;
            return;
        }
        if (line.compare(0, 3, "G4 ") == 0) {
            busy_ = 4;  // a dwell: milliseconds
            until_ = now + (w.count('P') ? w.at('P') / 1000 : 0);
            return;
        }
        if (line.compare(0, 4, "M400") == 0 || line == "M5" || line.compare(0, 3, "M3 ") == 0) {
            waiting_since_.reset();
            busy_ = 2;
            return;
        }
        if (line.compare(0, 3, "G0 ") == 0 || line.compare(0, 3, "G1 ") == 0) {
            if (w.count('F')) feed_ = w.at('F') / 60;
            for (int k = 0; k < 3; ++k) {
                const double from = plan_.empty() ? at[k] : plan_.back().to[k];
                target_[k] = w.count("XYZ"[k]) ? w.at("XYZ"[k]) + (relative_ ? from : origin[k]) : from;
            }
            if (plan_.size() >= blocks_) {
                busy_ = 1;
                return;
            }
            plan();
        }
        executed.push_back(line);
        reply("ok");
    }
    // Why a numbered line is asked for again; empty when it is taken.
    std::string misread() {
        if (line_[0] != 'N') return std::string();
        const bool restart = line_.find("M110") != std::string::npos;
        const size_t second = restart ? line_.find('N', 4) : std::string::npos, star = line_.find('*');
        const long number = std::atol(line_.c_str() + (second == std::string::npos ? 0 : second) + 1);
        if (!restart && number != last_ + 1) return "Line Number is not Last Line Number+1";
        if (star == std::string::npos) return "No Checksum with line number";
        int sum = 0;
        for (size_t i = 0; i < star; ++i) sum ^= line_[i];
        if (std::atoi(line_.c_str() + star + 1) != sum) return "checksum mismatch";
        last_ = number;
        return std::string();
    }
    void plan() {
        planned();
        Move m{};
        double length = 0;
        for (int k = 0; k < 3; ++k) {
            const double from = plan_.empty() ? at[k] : plan_.back().to[k];
            m.to[k] = target_[k];
            length += (target_[k] - from) * (target_[k] - from);
        }
        m.left = std::sqrt(length);
        m.speed = std::max(feed_, 1e-3);
        if (m.left > 1e-9) plan_.push_back(m);
    }

    MarlinSetup setup_;
    std::string line_, current_;
    std::deque<std::string> queue_;
    int busy_ = 0;
    std::optional<double> boots_until_;
    long last_ = 0;  // the number of the last line it took
    bool relative_ = false;
    std::mt19937 random_{7};
    double until_ = 0, next_busy_ = 0, feed_ = 50, free_at_ = 0, target_[3] = {0, 0, 0};
};

// The link a transport opens onto an emulated controller. poll: seconds a read waits for a reply.
class EmulatedLink : public kerfkite::server::Link {
public:
    EmulatedLink(Firmware &firmware, double poll) : firmware_(firmware), poll_(poll) {}
    void write(const std::string &bytes) override { firmware_.write(bytes); }
    std::string readline(size_t) override { return firmware_.readline(poll_); }
    void close() override {}

private:
    Firmware &firmware_;
    double poll_;
};

}  // namespace emulated

#endif
