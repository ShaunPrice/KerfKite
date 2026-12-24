// The Grbl-family and Marlin transports, the device that selects between them, and the rotary readback check.
// Ported statement for statement from studio/controller.py, studio/marlin.py, studio/device.py and
// studio/rotary.py's controller_rotary_axes; see machine.hpp.
#include "machine.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <regex>
#include <thread>
#include <iterator>
#include <map>
#include <utility>

#include "clock.hpp"
#include "kerfkite/errors.hpp"
#include "kerfkite/number_text.hpp"

namespace kerfkite {
namespace server {

namespace {

using json = Json;

// f'{value:.{places}f}'.
std::string fixed(double value, int places) {
    std::string out;
    if (text::fixed(out, value, places)) return out;
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.*f", places, value);
    return buffer;
}

std::string lower(std::string text) {
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::string upper(std::string text) {
    for (char &c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

std::string strip(const std::string &text) {
    size_t a = 0, b = text.size();
    while (a < b && std::isspace(static_cast<unsigned char>(text[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(text[b - 1]))) --b;
    return text.substr(a, b - a);
}

std::vector<std::string> split_space(const std::string &text) {
    std::vector<std::string> words;
    std::string word;
    for (const char c : text) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!word.empty()) words.push_back(word);
            word.clear();
        } else {
            word += c;
        }
    }
    if (!word.empty()) words.push_back(word);
    return words;
}

std::string without_spaces(std::string text) {
    text.erase(std::remove(text.begin(), text.end(), ' '), text.end());
    return text;
}
std::vector<std::string> split(const std::string &text, char separator) {
    std::vector<std::string> parts;
    size_t at = 0;
    for (;;) {
        const size_t next = text.find(separator, at);
        parts.push_back(text.substr(at, next == std::string::npos ? std::string::npos : next - at));
        if (next == std::string::npos) return parts;
        at = next + 1;
    }
}

bool starts(const std::string &text, const char *prefix) { return text.compare(0, std::strlen(prefix), prefix) == 0; }

// float(text) for what controllers write: optional sign, digits, a point, an exponent, inf and nan.
bool python_float(const std::string &given, double &out) {
    const std::string text = strip(given);
    if (text.empty()) return false;
    const std::string word = lower(text);
    const std::string bare = word[0] == '+' || word[0] == '-' ? word.substr(1) : word;
    if (bare == "inf" || bare == "infinity" || bare == "nan") {
        out = bare == "nan" ? std::nan("") : (word[0] == '-' ? -INFINITY : INFINITY);
        return true;
    }
    static const std::regex number(R"([+-]?(\d+\.?\d*|\.\d+)([eE][+-]?\d+)?)");
    if (!std::regex_match(text, number)) return false;
    out = std::strtod(text.c_str(), nullptr);
    return true;
}

// float(value) of a JSON value as Python takes it: a number, a boolean, or text.
bool python_float(const json *value, double &out) {
    if (!value) return false;
    if (value->is_boolean()) {
        out = value->get<bool>() ? 1.0 : 0.0;
        return true;
    }
    if (value->is_number()) {
        out = value->get<double>();
        return true;
    }
    if (value->is_string()) return python_float(value->get<std::string>(), out);
    return false;
}

// Controller text as Python decodes it: ASCII, anything else replaced.
std::string ascii(const std::string &raw) {
    std::string out;
    for (const unsigned char c : raw) {
        if (c < 0x80) out += static_cast<char>(c);
        else out += "\xef\xbf\xbd";
    }
    return out;
}

class Log {
public:
    void append(const std::string &line) {
        lines_.push_back(line);
        while (lines_.size() > 80) lines_.pop_front();
    }
    json to_json() const {
        json out = json::array();
        for (const std::string &line : lines_) out.push_back(line);
        return out;
    }

private:
    std::deque<std::string> lines_;
};

json opt(const std::optional<std::string> &value) { return value ? json(*value) : json(); }

// Progress as Python keeps it: 0 and 100 are integers, anything between a float.
json progress_json(double progress) {
    if (progress == 0) return json(0);
    if (progress == 100) return json(100);
    return json(progress);
}

// ---- What both transports share ----------------------------------------------------------------------------

// The lock on a transport's state. The transport's loop takes it again and again; whoever else wants it says so
// first, and the loop stands aside, so that Stop is never kept waiting behind a job's lines.
class Turn {
public:
    Turn(std::recursive_mutex &m, std::atomic<int> &waiting) : m_(m) {
        ++waiting;
        m_.lock();
        --waiting;
    }
    ~Turn() { m_.unlock(); }
    Turn(const Turn &) = delete;
    Turn &operator=(const Turn &) = delete;

private:
    std::recursive_mutex &m_;
};

// Between two turns of a loop on a real link: a moment for whoever waits for the lock.
void stand_aside(const std::atomic<int> &waiting) {
    for (int i = 0; i < 1000 && waiting > 0; ++i) std::this_thread::sleep_for(std::chrono::microseconds(50));
    std::this_thread::yield();
}

// Waits for what a transport's loop does, for so many seconds of the wall's clock at the most.
bool within(double seconds, const std::function<bool()> &done) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (!done()) {
        if (std::chrono::steady_clock::now() >= end) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

// What Grbl's numbered messages mean (error:N answers a line, ALARM:N locks the machine).
const char *error_meaning(int number) {
    switch (number) {
    case 1: return "a G-code word needs a letter and a value";
    case 2: return "a number is missing or malformed";
    case 3: return "the controller does not know this $ command";
    case 5: return "homing is not enabled on this controller ($22)";
    case 7: return "the stored settings could not be read";
    case 8: return "this command needs an idle controller";
    case 9: return "the controller is locked; unlock or home it first";
    case 10: return "soft limits need homing to be enabled ($22)";
    case 11: case 14: return "the line is too long for the controller";
    case 13: return "the safety door is open";
    case 15: return "the jog would leave the machine's travel";
    case 16: return "the jog command is not valid";
    case 17: return "laser mode needs a PWM output";
    case 20: return "the controller does not support this command";
    case 21: return "two commands on one line contradict each other";
    case 22: return "the feed rate is not set";
    case 24: case 25: case 26: case 27: case 28: case 29: case 30: case 31: case 32: case 33: case 34: case 35: case 36: case 37: case 38:
        return "the G-code line is not valid";
    default: return "";
    }
}
const char *alarm_meaning(int number, const std::string &firmware) {
    switch (number) {
    case 1: return "a limit switch was hit; the position may be lost";
    case 2: return "the move would leave the machine's travel";
    case 3: return "the controller was stopped while moving; the position may be lost";
    case 4: return "the probe was already touching before the move";
    case 5: return "the probe did not touch anything";
    case 6: return "homing was stopped";
    case 7: return "the safety door was opened while homing";
    case 8: return "homing did not clear the limit switch";
    case 9: return "homing did not find the limit switch";
    case 10:  // each firmware has its own from here on
        return starts(firmware, "GrblHAL") ? "the emergency stop is pressed"
               : firmware.find("FluidNC") != std::string::npos || starts(firmware, "Grbl 1.3") ? "the spindle could not be controlled"
               : starts(firmware, "Grbl 1.1")                                                  ? "homing did not find the second limit switch"
                                                                                              : "";
    default: return "";
    }
}
// "ALARM:1" as "ALARM:1 (a limit switch was hit; the position may be lost)".
std::string explained(const std::string &line, const std::string &firmware = std::string()) {
    const size_t colon = line.find(':');
    char *end = nullptr;
    const long number = colon == std::string::npos ? 0 : std::strtol(line.c_str() + colon + 1, &end, 10);
    const std::string meaning = number <= 0 || !end || *end ? "" : starts(line, "ALARM:") ? alarm_meaning(static_cast<int>(number), firmware) : error_meaning(static_cast<int>(number));
    return meaning.empty() ? line : line + " (" + meaning + ")";
}

// The words of a G-code line, however it is spaced: "G10L20P1X0" and "G10 L20 P1 X0" are the same to a controller.
std::vector<std::pair<char, double>> words_of(const std::string &line) {
    std::vector<std::pair<char, double>> out;
    for (size_t i = 0; i < line.size();) {
        const char letter = line[i++];
        if (letter == ';') break;
        if (letter == '(') {  // a comment says nothing to the machine
            i = line.find(')', i);
            if (i == std::string::npos) break;
        }
        if (letter < 'A' || letter > 'Z') continue;
        const size_t end = std::min(line.find_first_not_of("+-.0123456789 ", i), line.size());
        double value = 0;
        if (python_float(without_spaces(line.substr(i, end - i)), value)) out.emplace_back(letter, value);
        i = end;
    }
    return out;
}

// Where work zero is, as far as this program can know: the axes on which it is not where the operator set it.
//
// A controller keeps its position in steps and its work zero in millimetres. So work zero is somewhere else as soon as
// an axis has other steps per millimetre or runs the other way, and a controller that homes counts from somewhere else
// after its next homing when what says where the switches are has changed. The program follows the settings it writes,
// and compares what the controller reports each time with what it reported before: they may have been changed at the
// controller itself, from another program or by restoring what the firmware came with.
class WorkZero {
public:
    static constexpr int kEvery = 0x1ff;  // nine axes, the most a controller has

    // The axes' letters, in the order of the controller's lists ($100, $101, ... and the bits of $3).
    void letters(const std::string &names) { letters_ = names; }

    // The controller does not know where it stands on X, Y and Z.
    void lose() {
        lost_ = 7;
        homed_ = false;
    }

    // Homed: it knows again, but may count from another place than before.
    void homed() {
        lost_ = 0;
        moved_ |= homing_ | unhomed_;
        homing_ = unhomed_ = 0;
        homed_ = true;
    }

    // Marlin has homed: on the axes it did, G92 is forgotten and the zero is where the machine homed to.
    void forgotten(const std::string &line) {
        int axes = 0;
        for (const char letter : line) axes |= axis_of(letter);  // "G28 X" has no number
        lost_ |= axes ? axes : 7;
    }

    // Grbl has been reset: what G92 set is gone, and work zero is where it was before. So is the tool length of G43.1.
    void reset() {
        moved_ |= temporary_;
        temporary_ = 0;
        no_tool_length();
    }

    // The controller has carried out a line.
    void answered(const std::string &given) {
        std::string line = upper(given);
        if (!line.empty() && line[0] == '$') {
            line = without_spaces(line);
            const size_t equals = line.find('=');
            if (equals == std::string::npos || starts(line, "$J=")) return;
            const std::string key = lower(line.substr(1, equals - 1)), value = line.substr(equals + 1);
            if (key == "rst") {
                // $RST=$ and $RST=* bring back the settings the firmware came with, $RST=# and $RST=* forget every work zero.
                moved_ = kEvery;
                if (value != "#") homing_ = kEvery;
                return;
            }
            const auto before = known_.find(key);
            if (before == known_.end() || !same(before->second, value, 0)) changed(key, before == known_.end() ? nullptr : &before->second, value);
            known_[key] = value;
            return;
        }
        const std::vector<std::pair<char, double>> words = words_of(line);
        const auto has = [&](char letter, double value) { return std::find(words.begin(), words.end(), std::make_pair(letter, value)) != words.end(); };
        // Marlin: the stored settings read back, or those the firmware came with.
        if (has('M', 501) || has('M', 502)) moved_ = kEvery;
        if (has('G', 92.1)) moved_ |= std::exchange(temporary_, 0);
        if (has('G', 49)) no_tool_length();
        if (has('G', 43.1)) tool_length_ = true;
        const bool zeroes = (has('G', 10) && has('L', 20) && has('P', 1)) || has('G', 92), steps = has('M', 92);
        if (!zeroes && !steps) return;
        for (const auto &word : words) {
            const int axis = axis_of(word.first);
            if (!axis) continue;
            if (zeroes) {
                if (has('G', 92)) temporary_ |= axis;
                if (word.first == 'Z') zero_with_tool_ = tool_length_;
                lost_ &= ~axis;
                moved_ &= ~axis;
                unhomed_ = homed_ ? unhomed_ & ~axis : unhomed_ | (axis & 7);
                continue;
            }
            const std::string key = lower(std::string("m92 ") + word.first), value = fixed(word.second, 6);
            const auto before = known_.find(key);
            if (before == known_.end() || !same(before->second, value, 0)) moved_ |= axis;
            known_[key] = value;
        }
    }

    // What the controller reports a setting to be: `rounded` is how far its print may be from what it holds. The first
    // report is only learned: nobody says what it was before.
    void reported(const std::string &name, const std::string &value, double rounded) {
        const std::string key = lower(name);
        const auto before = known_.find(key);
        if (before != known_.end()) {
            if (same(before->second, value, rounded)) return;  // keep the finer figure
            changed(key, &before->second, value);
        }
        known_[key] = value;
    }
    void reported_steps(char axis, const std::string &value) {
        if (axis_of(axis)) reported(std::string("m92 ") + axis, value, 0.0051);  // M503 prints two decimals
    }

    // The axes work zero is not known on, of a controller that has the first `count` axes.
    int unknown(int count) const { return (lost_ | moved_) & ((1 << count) - 1); }

    // The axes "Set work zero" is for: X, Y and Z, and any other whose zero has moved. A rotary axis that has kept its
    // zero is left as it is, because its start angle is set at the machine.
    std::string to_set(int count) const {
        std::string out = "XYZ";
        for (int k = 3; k < count && k < static_cast<int>(letters_.size()); ++k)
            if (moved_ >> k & 1) out += letters_[static_cast<size_t>(k)];
        return out;
    }

    // How many axes Marlin has, going by its steps per millimetre: it does not say.
    int marlin_axes() const {
        int count = 3;
        for (int k = 3; k < static_cast<int>(letters_.size()); ++k)
            if (known_.count(lower(std::string("m92 ") + letters_[static_cast<size_t>(k)]))) count = k + 1;
        return count;
    }

private:
    int axis_of(char letter) const {
        const size_t at = letters_.find(letter);
        return at == std::string::npos ? 0 : 1 << at;
    }

    static bool same(const std::string &a, const std::string &b, double rounded) {
        double x = 0, y = 0;
        if (!python_float(a, x) || !python_float(b, y)) return lower(a) == lower(b);
        return x == y || std::fabs(x - y) <= rounded;
    }

    // The axes on which two masks differ; every axis when one of them is not known.
    static int turned(const std::string *before, const std::string &now) {
        double was = 0, is = 0;
        if (!before || !python_float(*before, was) || !python_float(now, is) || !(was >= 0 && was <= 65535) || !(is >= 0 && is <= 65535)) return kEvery;
        return (static_cast<int>(was) ^ static_cast<int>(is)) & kEvery;
    }

    // A setting has another value: which axes' zero has moved with it, or will at the next homing.
    void changed(const std::string &key, const std::string *before, const std::string &now) {
        if (!key.empty() && std::all_of(key.begin(), key.end(), [](char c) { return c >= '0' && c <= '9'; })) {
            const int number = key.size() > 4 ? 0 : std::atoi(key.c_str());
            double value = 0;
            // The axes that after homing stand at the end of their travel and not at 0.
            const auto ends = known_.find("23");
            const int far = ends == known_.end() ? kEvery : turned(&kNone, ends->second);
            if (number >= 100 && number <= 108) {  // steps per millimetre or degree
                moved_ |= 1 << (number - 100);
                homing_ |= far & 1 << (number - 100);  // that end is as many millimetres from 0, and so other steps
            }
            if (number == 3) {  // which way an axis runs, to its switch too
                moved_ |= turned(before, now);
                homing_ |= turned(before, now);
            }
            if (number == 23) homing_ |= turned(before, now);                            // at which end its switch is
            if (number == 27 || (number == 22 && python_float(now, value) && value != 0)) homing_ = kEvery;  // how far off the switch it stops; whether it homes
            if (number >= 130 && number <= 138) homing_ |= far & 1 << (number - 130);  // its travel
            return;
        }
        if (starts(key, "m92 ")) {
            moved_ |= axis_of(static_cast<char>(std::toupper(static_cast<unsigned char>(key[4]))));
            return;
        }
        // Settings by name: $/axes/x/steps_per_mm of FluidNC, $X/StepsPerMm and $Stepper/DirInvert of Grbl_ESP32.
        const std::string path = "/" + key;
        const auto names = [&](const char *part) { return path.find(part) != std::string::npos; };
        int axes = 0;
        for (size_t k = 0; k < letters_.size(); ++k) {
            const std::string letter = "/" + lower(std::string(1, letters_[k])) + "/";
            if (starts(path, letter.c_str()) || names(("/axes" + letter).c_str())) axes |= 1 << k;
        }
        if (!axes) axes = kEvery;
        if (names("homing") || names("/home/") || names("pulloff") || names("max_travel") || names("maxtravel")) homing_ |= axes;
        else if (names("steps_per_mm") || names("stepspermm") || names("direction") || names("dirinvert")) moved_ |= axes, homing_ |= axes;
    }

    // Z zero set while a tool length was in use is elsewhere without it.
    void no_tool_length() {
        if (std::exchange(zero_with_tool_, false)) moved_ |= axis_of('Z');
        tool_length_ = false;
    }

    inline static const std::string kNone = "0";
    std::string letters_ = "XYZABCUVW";
    int lost_ = 0;    // the controller itself does not know: homing answers for it
    int moved_ = 0;   // it knows, and work zero is elsewhere: only setting it again answers for it
    int homing_ = 0;  // the same from the next homing on
    bool homed_ = true;  // since the controller last lost its position, or it has not said that it did
    int unhomed_ = 0;    // zero was set when it had: it counted from anywhere then, and homing makes it count from elsewhere
    int temporary_ = 0;  // set with G92: Grbl forgets it when it is reset
    bool tool_length_ = false, zero_with_tool_ = false;  // the same of G43.1
    std::map<std::string, std::string> known_;  // the settings, by their names in lower case
};

// Whether a line may be sent while earlier ones are still unanswered. Only motion, units, planes, dwells and the
// outputs may: a line that writes the controller's memory ($n=, G10) makes it deaf to its serial port for some
// milliseconds, and what follows a probe or a $ command depends on how it went. Those are sent alone.
bool streams(const std::string &line) {
    if (line.empty() || line[0] == '$') return false;
    for (const std::string &word : split_space(line)) {
        if (word[0] != 'G' && word[0] != 'M') {
            if (word[0] < 'A' || word[0] > 'Z') return false;
            continue;
        }
        double value = 0;
        if (!python_float(word.substr(1), value)) return false;
        static const double g[] = {0, 1, 2, 3, 4, 17, 18, 19, 20, 21, 40, 49, 54, 80, 90, 91, 94}, m[] = {3, 4, 5, 7, 8, 9};
        const bool known = word[0] == 'G' ? std::find(std::begin(g), std::end(g), value) != std::end(g)
                                          : std::find(std::begin(m), std::end(m), value) != std::end(m);
        if (!known) return false;
    }
    return true;
}

// Whether the spindle or laser may be on after a line, when it was as given before.
bool turning(const std::string &line, bool before) {
    if (line.find('M') == std::string::npos && line.find('m') == std::string::npos) return before;
    for (const auto &word : words_of(upper(line)))
        if (word.first == 'M') before = word.second == 3 || word.second == 4 ? true : word.second == 5 || word.second == 2 || word.second == 30 ? false : before;
    return before;
}

// Whether the work coordinates in use are others than G54's after a line, when they were as given before.
bool elsewhere(const std::string &line, bool before) {
    if (line.find('5') == std::string::npos) return before;
    for (const auto &word : words_of(upper(line)))
        if (word.first == 'G' && word.second >= 54 && word.second < 60) before = word.second != 54;
    return before;
}

// The seconds a line asks the controller to wait (G4 P), and 0 for any other.
double dwell_of(const std::string &line) {
    const std::vector<std::string> parts = split_space(line);
    bool dwell = false;
    double seconds = 0;
    for (const std::string &word : parts) {
        if (word == "G4" || word == "G04") dwell = true;
        if (word[0] == 'P') python_float(word.substr(1), seconds);
    }
    return dwell && std::isfinite(seconds) && seconds > 0 ? seconds : 0;
}

// The same for Marlin, to which P is milliseconds and S seconds.
double marlin_dwell_of(const std::string &line) {
    bool dwell = false;
    double seconds = 0;
    for (const auto &word : words_of(upper(line))) {
        if (word.first == 'G' && word.second == 4) dwell = true;
        if (word.first == 'P' || word.first == 'S') seconds = word.first == 'P' ? word.second / 1000 : word.second;
    }
    return dwell && std::isfinite(seconds) && seconds > 0 ? seconds : 0;
}

// ---- Grbl ---------------------------------------------------------------------------------------------------

class Grbl : public Machine {
public:
    Grbl(const MachineOptions &options, std::vector<std::string> queries) : options_(options), queries_(std::move(queries)) {
        if (!options_.clock) options_.clock = monotonic_seconds;
    }
    ~Grbl() override { disconnect(); }

    Json ports() override {
        json out = json::array();
        for (const PortInfo &p : options_.ports()) {
            json port = json::object();
            port["device"] = p.device;
            port["description"] = p.description;
            out.push_back(port);
        }
        return out;
    }

    Json status() override {
        Turn hold(m_, waiting_);
        json out = json::object();
        out["connected"] = connected_;
        out["simulated"] = simulated_;
        // Its last word is not what it does now: one whose power was cut is not idle.
        out["state"] = !simulated_ && connected_ && !active_ && state_ == "Idle" && options_.clock() - last_status_ > 3 ? std::string("Not answering") : state_;
        out["error"] = opt(error_);
        // A command the controller refused without stopping anything, counted so that it is shown once.
        out["notice"] = opt(notice_);
        out["notices"] = notices_;
        // Whether Home and Unlock may be sent: the link is alive and the settings are read, whatever stopped it.
        out["recoverable"] = !simulated_ && recoverable();
        out["position_lost"] = !simulated_ && zero_.unknown(axes_) != 0;
        out["zero_axes"] = simulated_ ? std::string("XYZ") : zero_.to_set(axes_);
        out["position"] = position_.is_null() ? json() : position_;
        out["work_position"] = work_position();
        out["settings"] = settings_;
        out["position_count"] = position_count_;
        out["spindle_type"] = opt(spindle_type_);
        json identification = json::array();
        for (const std::string &row : identification_) identification.push_back(row);
        out["identification"] = identification;
        out["banner"] = opt(banner_);
        out["ready"] = ready_;
        out["progress"] = progress_json(progress_);
        out["probe_count"] = static_cast<long long>(probes_.size());
        out["log"] = log_.to_json();
        out["active"] = active_;
        return out;
    }

    void connect(const std::string &port) override {
        if (port != "simulator") {
            bool listed = false;
            for (const PortInfo &p : options_.ports()) listed = listed || p.device == port;
            if (!listed) throw ValueError("Select an available USB serial port");
        }
        disconnect();
        Turn hold(m_, waiting_);
        error_.reset();
        notice_.reset();
        was_at_start_ = std::exchange(at_start_, false);
        position_ = json();
        position_count_ = 0;
        progress_ = 0;
        probes_.clear();
        offset_[0] = offset_[1] = offset_[2] = 0.0;
        forget_readback();
        zero_.letters("XYZABCUVW");
        banner_.reset();
        ever_ready_ = placed_ = false;
        unplaced_ = 0;
        stopped_by_.reset();
        reset_at_.reset();
        partial_.clear();
        inches_ = false;
        restarted_ = relative_ = false;
        elsewhere_ = port != "simulator";  // until it restarts, or is told: nobody knows what was used before
        unit_ = 1;
        window_ = kWindow;
        simulated_ = port == "simulator";
        ready_ = simulated_;
        state_ = simulated_ ? "Idle" : "Connecting";
        if (simulated_) {
            settings_["30"] = 1000;
            settings_["32"] = 0;
        } else {
            try {
                link_ = options_.open(port);
            } catch (const std::exception &e) {
                state_ = "Disconnected";
                throw RuntimeError(std::string("Cannot open serial port: ") + e.what());
            }
        }
        connected_ = true;
        last_status_ = simulated_ ? options_.clock() : 0;
        // Allow USB-reset boot banners to settle before querying configuration.
        ask_at_ = options_.clock() + 2;
        stop_ = false;
        ended_ = false;
        thread_ = std::thread([this] {
            loop();
            ended_ = true;
        });
    }

    // What moves or turns is stopped first, and the port stays open until the controller has confirmed it: a reset that it
    // did not hear is sent again, and a port that closes at once can lose what was still on its way out.
    void disconnect() override {
        {
            Turn hold(m_, waiting_);
            if (link_ && connected_) {
                try {
                    if (active_ || (turning_ && reported_ != "Idle")) {
                        if (active_) zero_.lose();
                        clear();
                        ready_ = false;
                        forget_readback();
                        soft_reset();
                        turning_ = false;
                    } else if (turning_) {
                        // Left on by a macro: without a connection nobody could turn it off. One that holds reads no line.
                        send("M5", options_.clock());
                    }
                } catch (...) {
                }
            }
        }
        if (thread_.get_id() != std::this_thread::get_id())
            within(2.5, [this] {
                Turn hold(m_, waiting_);
                return ended_ || !link_ || !connected_ || (!reset_at_ && sent_.empty());
            });
        {
            Turn hold(m_, waiting_);
            stop_ = true;
            if (link_) {
                try {
                    link_->close();
                } catch (...) {
                }
                link_.reset();
            }
            connected_ = false;
            ready_ = false;
            state_ = "Disconnected";
            clear();
        }
        if (thread_.joinable() && thread_.get_id() != std::this_thread::get_id()) thread_.join();
    }

    void start(const std::vector<std::string> &lines) override {
        Turn hold(m_, waiting_);
        idle();
        const double asked = options_.clock();
        if (lines.empty()) throw ValueError("Empty job");
        for (const std::string &s : lines)
            if (s.find('\n') != std::string::npos || s.find('\r') != std::string::npos || s.size() > 78 ||
                std::any_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; }))
                throw ValueError("Invalid G-code line");
        queue_.assign(lines.begin(), lines.end());
        probes_.clear();
        total_ = static_cast<long>(lines.size());
        acked_ = 0;
        progress_ = 0;
        active_ = true;
        restarted_ = false;
        strict_ = false;
        single_.clear();
        state_ = "Run";
        // Taking in a job of a million lines keeps the link waiting: that is not the controller's silence.
        last_status_ += options_.clock() - asked;
    }

    // A program whose lines depend on one another is sent one line at a time.
    void start_checked(const std::vector<std::string> &lines) override {
        Turn hold(m_, waiting_);
        start(lines);
        strict_ = true;
    }

    bool probes() const override { return true; }
    std::string zeroing() const override { return "G10"; }

    // The simulator's touch plate sits on a corner of the stock, wherever the operator left the cutter: its left
    // face is 12.5 mm to the left of the cutter, its front face 9.5 mm in front and its top 7.3 mm below. The
    // zeroing program is not told this: it has to find the plate by probing.
    void expect_touch_plate(double thickness, double wall, double radius) override {
        Turn hold(m_, waiting_);
        if (!simulated_) return;
        const auto at = [&](const char *axis) { return position_.is_null() ? 0.0 : position_[axis].get<double>(); };
        plate_.on = true;
        plate_.x = at("x") + offset_[0] - 12.5 + wall;  // the stock's corner is the plate's wall inside its faces
        plate_.y = at("y") + offset_[1] - 9.5 + wall;
        plate_.top = at("z") + offset_[2] - 7.3;
        plate_.thickness = thickness;
        plate_.wall = wall;
        plate_.radius = radius;
    }

    std::vector<std::string> probe_reports() override {
        Turn hold(m_, waiting_);
        return probes_;
    }

    void command(const std::string &action, const Json &fields) override {
        Turn hold(m_, waiting_);
        if (!connected_) throw RuntimeError("Connect first");
        if (action == "reset") {
            // Nothing more is sent, whether or not the port takes the reset.
            clear();
            ready_ = simulated_;
            state_ = simulated_ ? "Idle" : "Stopped";
            if (simulated_) {
                error_.reset();
                relative_ = false;
                unit_ = 1;
                return;
            }
            error_ = "Stopped. Check the machine, then use Unlock or Home before going on.";
            log_.append(*error_);
            forget_readback();
            try {
                soft_reset();
            } catch (const std::exception &e) {
                error_ = std::string("The stop could not be sent (") + e.what() + "). Use the machine's own emergency stop";
                log_.append(*error_);
                throw RuntimeError(*error_);
            }
            return;
        }
        if (action == "hold") {
            if (simulated_) {
                if (active_) {
                    paused_ = true;
                    state_ = "Hold";
                }
                return;
            }
            if (!paused_ || resume_requested_at_) {
                hold_requested_at_ = hold_sent_at_ = options_.clock();
                resume_requested_at_.reset();
                paused_ = true;
                state_ = "Hold requested";
            }
            try {
                write("!");
            } catch (const std::exception &e) {
                fault(std::string("The feed hold could not be sent (") + e.what() + "); job aborted");
                throw RuntimeError(*error_);
            }
            return;
        }
        if (action == "resume") {
            const double now = options_.clock();
            if (!simulated_) check_timeouts(now);
            if (error_ || (active_ && !ready_ && !recovering()) || !paused_) throw RuntimeError("No resumable held job");
            if (!simulated_ && (!held_since_ || state_ != "Hold" || now - last_status_ > 2))
                throw RuntimeError("Wait for a fresh, fully stopped feed hold before resuming");
            write("~");
            end_confirmed_hold(now);
            hold_requested_at_.reset();
            if (simulated_) {
                paused_ = false;
                state_ = active_ ? "Run" : "Idle";
            } else {
                // Keep subsequent host lines queued until firmware reports Run or Idle.
                resume_requested_at_ = now;
                state_ = "Resuming";
            }
            return;
        }
        if (action == "home" || action == "unlock") {
            // The two commands a locked or stopped controller takes. Either also acknowledges what stopped it.
            if (!simulated_ && (state_ == "Alarm" || error_)) {
                if (!recoverable()) throw RuntimeError("The controller is not answering yet; wait a moment, or reconnect");
                launch(action == "home" ? "$H" : "$X");
                return;
            }
        }
        idle();
        std::string line;
        if (action == "jog") {
            const json *axis = fields.is_object() ? fields.find("axis") != fields.end() ? &*fields.find("axis") : nullptr : nullptr;
            if (!axis || !(axis->is_string() && (*axis == json("X") || *axis == json("Y") || *axis == json("Z"))))
                throw ValueError("Invalid jog axis");
            double distance = 0, feed = 0;
            const auto field = [&](const char *name) -> const json * {
                const auto found = fields.find(name);
                return found == fields.end() ? nullptr : &*found;
            };
            if (!python_float(field("distance"), distance) || !python_float(field("feed"), feed))
                throw ValueError("Invalid jog distance/feed");
            if (!std::isfinite(distance) || !std::isfinite(feed) || !(0 < std::fabs(distance) && std::fabs(distance) <= 10) ||
                !(0 < feed && feed <= 1000))
                throw ValueError("Jog limited to 10 mm and 1000 mm/min");
            line = "$J=G91 G21 " + axis->get<std::string>() + fixed(distance, 3) + " F" + fixed(feed, 1);
        } else if (action == "home") {
            line = "$H";
        } else if (action == "unlock") {
            line = "$X";
        } else if (action == "zero") {
            line = elsewhere_ ? "G54 G10 L20 P1" : "G10 L20 P1";  // the zero of a job, and the one shown from now on
            for (const char axis : simulated_ ? std::string("XYZ") : zero_.to_set(axes_)) line += std::string(" ") + axis + "0";
        } else {
            throw ValueError("Unsupported command");
        }
        start({line});
        if (!simulated_) single_ = line;
    }

private:
    // Characters Grbl 1.1 can hold for lines it has not read yet, less one; its $I report may say otherwise.
    static constexpr size_t kWindow = 127;
    // The homing cycle ends by itself, with an alarm when it finds no switch; this is only for a dead link.
    static constexpr double kHomingSeconds = 300;

    // $H or $X on its own, from a locked or stopped controller.
    void launch(const std::string &line) {
        paused_ = false;
        hold_requested_at_.reset();
        held_since_.reset();
        resume_requested_at_.reset();
        queue_.assign(1, line);
        probes_.clear();
        total_ = 1;
        acked_ = 0;
        progress_ = 0;
        active_ = true;
        strict_ = true;
        single_ = line;
        stopped_by_ = error_;  // it stands again when the controller refuses
        error_.reset();
        state_ = line == "$H" ? "Home" : "Unlocking";
    }

    bool recovering() const { return active_ && (single_ == "$H" || single_ == "$X"); }
    bool homing() const { return active_ && !sent_.empty() && sent_.front() == "$H"; }
    bool readback() const { return !reset_at_ && settings_.contains("30") && settings_.contains("32") && sent_.empty() && init_remaining_.empty() && !ask_at_; }
    // Whether it is at work on moves from before this connection, or holds them. It is asked for its settings when it has finished:
    // until then what it says is about them, its receive buffer may be full, and one that holds reads no line.
    bool at_work(double now) const {
        if (now - last_status_ > 3) return false;  // or it was, and has been switched off since
        return reported_ == "Run" || reported_ == "Jog" || reported_ == "Home" || (!error_ && (reported_ == "Hold" || reported_ == "Tool" || starts(reported_, "Door")));
    }
    bool recoverable() const {
        return connected_ && link_ && !active_ && readback() && options_.clock() - last_status_ <= 2 && (reported_ == "Alarm" || reported_ == "Idle");
    }

    // The controller has restarted, or is about to: what it said about itself is asked for again.
    void forget_readback() {
        settings_ = json::object();
        identification_.clear();
        spindle_type_.reset();
        position_count_ = 0;
        work_offset_ = json();
        reported_.clear();
        init_remaining_.assign(queries_.begin(), queries_.end());
        sent_.clear();
        in_flight_ = 0;
        ready_ = false;
    }

    // The position in work coordinates, where the controller has said enough: its machine position and offset.
    json work_position() const {
        if (position_.is_null() || !position_.contains("basis")) return json();
        json out = position_;
        out["basis"] = "WPos";
        if (position_.at("basis") == json("WPos")) return out;
        if (work_offset_.is_null()) return json();
        for (const auto &item : work_offset_.items()) {
            const std::string axis(item.key());
            if (out.contains(axis)) out[axis] = out[axis].get<double>() - item.value().get<double>();
        }
        return out;
    }

    // X, Y and Z of the machine position; empty until a controller that reports work coordinates ($10=0) has said where their zero is.
    std::vector<double> machine_position() const {
        std::vector<double> out;
        if (position_.is_null()) return out;
        const bool work = position_.at("basis") == json("WPos");
        if (work && work_offset_.is_null()) return out;
        for (const char *axis : {"x", "y", "z"}) out.push_back(position_.at(axis).get<double>() + (work ? work_offset_.at(axis).get<double>() : 0));
        return out;
    }

    // The numbers of a report's field, "MPos:1.000,2.000,3.000"; empty when it is damaged.
    static std::vector<double> numbers(const std::string &part) {
        std::vector<double> values;
        for (const std::string &v : split(split(part, ':')[1], ',')) {
            double x = 0;
            if (!python_float(v, x) || !std::isfinite(x)) return {};
            values.push_back(x);
        }
        return values;
    }

    // The same in millimetres: a controller with $13=1 reports the axes that run straight in inches.
    std::vector<double> millimetres(const std::string &part) const {
        std::vector<double> values = numbers(part);
        for (size_t k = 0; inches_ && k < values.size() && k < 3; ++k) values[k] *= 25.4;
        return values;
    }
    // [PRB:x,y,z:1] in millimetres.
    std::string contact(const std::string &line) const {
        const std::vector<double> values = inches_ ? millimetres(line) : std::vector<double>();
        const size_t flag = line.rfind(':');
        if (values.size() < 3 || flag <= 5) return line;
        std::string out = "[PRB:";
        for (size_t k = 0; k < values.size(); ++k) out += (k ? "," : "") + fixed(values[k], 4);
        return out + line.substr(flag);
    }

    // By its banner, or what it says of itself.
    std::string firmware() const {
        const bool hal = std::find(identification_.begin(), identification_.end(), "[FIRMWARE:grblHAL]") != identification_.end();
        return hal ? "GrblHAL" : banner_.value_or("");
    }

    void notice(const std::string &text) {
        notice_ = text;
        ++notices_;
    }

    void send(const std::string &line, double now) {
        turning_ = turning(line, turning_);
        elsewhere_ = elsewhere(line, elsewhere_);
        write(line + "\n");
        if (sent_.empty()) sent_at_ = now;
        sent_.push_back(line);
        in_flight_ += line.size() + 1;
    }

    // Whether the next line may go now: when nothing is unanswered, or when it fits in the controller's receive
    // buffer beside what is. Waiting for each answer would leave the planner short of moves, and the cutter
    // standing in the cut, whenever a job's moves are shorter than a few hundredths of a second.
    bool may_send() const {
        if (sent_.empty()) return true;
        return options_.streaming && !strict_ && streams(sent_.back()) && streams(queue_.front()) && in_flight_ + queue_.front().size() + 1 <= window_;
    }

    void write(const std::string &data) {
        if (link_) link_->write(data);
    }

    void clear() {
        queue_.clear();
        plate_.on = false;
        sent_.clear();
        in_flight_ = 0;
        active_ = paused_ = draining_ = idle_seen_ = strict_ = false;
        single_.clear();
        hold_requested_at_.reset();
        held_since_.reset();
        resume_requested_at_.reset();
    }

    // Stops the controller and keeps the reason. Once: the controller answers a reset with its banner and an
    // alarm, which must neither replace the reason nor cause another reset.
    void fault(const std::string &text) {
        if (error_) {
            log_.append(text);
            return;
        }
        error_ = text;
        log_.append(text);
        state_ = "Fault";
        clear();
        ready_ = false;
        if (simulated_) return;
        forget_readback();
        try {
            soft_reset();
        } catch (...) {
        }
    }

    // Grbl's reset: it answers with its banner, and is asked for its settings again then. A controller that is
    // writing its memory does not hear it, so without a banner it is sent again.
    void soft_reset() {
        resets_left_ = 3;
        restarted_ = false;
        reset_at_ = options_.clock();
        zero_.reset();
        write("\x18");
    }
    void repeat_reset(double now) {
        if (!reset_at_ || now - *reset_at_ < 1) return;
        if (resets_left_-- > 0) {
            reset_at_ = now;
            write("\x18");
        } else {
            reset_at_.reset();
            log_.append("The controller did not confirm the reset; use the machine's own emergency stop if it still moves");
            ask_at_ = now + 2;
        }
    }

    // The same for a feed hold: a controller that still says it runs, or stands idle in the middle of a job, has missed it.
    void repeat_hold(double now) {
        if (!hold_requested_at_ || held_since_ || resume_requested_at_ || now - hold_sent_at_ < 1 || last_status_ - hold_sent_at_ < 0.5) return;
        if (reported_ != "Run" && reported_ != "Idle") return;
        hold_sent_at_ = now;
        write("!");
    }

    void end_confirmed_hold(double now) {
        if (!held_since_) return;
        // A final acknowledgement can start the completion interval during the hold.
        if (!sent_.empty()) sent_at_ += now - std::max(*held_since_, sent_at_);
        if (draining_) drain_after_ += now - std::max(*held_since_, drain_after_);
        moving_at_ += now - std::max(*held_since_, moving_at_);
        held_since_.reset();
    }

    void check_timeouts(double now) {
        if (!active_) {
            // Asking for the settings. A controller that never answers is asked again from time to time.
            if (at_work(now)) sent_at_ = now;  // held, or moving still: it reads the question later
            if (sent_.empty() || now - sent_at_ <= options_.timeout) return;
            if (error_) {
                forget_readback();
                ask_at_ = now + 5;
            } else {
                fault("The controller did not answer; check the port and that it is switched on");
            }
            return;
        }
        // Grbl answers nothing while it homes, and "ok" only when it has finished.
        if (homing()) {
            if (now - sent_at_ > kHomingSeconds) fault("Homing did not finish; job aborted");
            return;
        }
        if (now - last_status_ > 3) {
            fault("Status timeout; job aborted");
        } else if (!held_since_ && !(resume_requested_at_ && (reported_ == "Hold" || reported_ == "Tool"))) {
            // An acknowledgement may wait for every move before it: M5 is answered when the cut has ended. The
            // controller is overdue when it neither answers nor says it is moving.
            const double answered = std::max(sent_at_, moving_at_), drained = std::max(drain_after_, moving_at_);
            if (!sent_.empty() && now - answered > options_.timeout + dwell_of(sent_.front())) fault("Acknowledgement timeout; job aborted");
            else if (draining_ && now - drained > 120) fault("Completion timeout; job aborted");
            else if (hold_requested_at_ && now - *hold_requested_at_ > options_.timeout) fault("Feed hold was not confirmed; job aborted");
            else if (resume_requested_at_ && now - *resume_requested_at_ > options_.timeout) fault("Resume was not confirmed; job aborted");
        }
    }

    void idle() {
        if (error_ && !simulated_ && recoverable()) throw RuntimeError("The controller was stopped. Check the machine, then use Unlock or Home");
        if (!connected_ || !ready_ || error_) throw RuntimeError("Controller is not ready; reconnect after resolving the fault");
        if (state_ == "Alarm") throw RuntimeError("The controller is locked. Home the machine, or check it is safe and use Unlock");
        if (active_ || paused_ || !sent_.empty() || !queue_.empty() || state_ != "Idle") throw RuntimeError("Controller must be idle");
        if (!simulated_ && options_.clock() - last_status_ > 2) throw RuntimeError("Controller status is stale");
    }

    double surface(double x, double y) const {
        if (options_.surface) return options_.surface(x, y);
        return 0.0015 * x - 0.001 * y + 0.00001 * std::pow(x - 40, 2);
    }

    // _simulate: the simulated position through one line; false when a probe finds no surface.
    bool simulate(const std::string &line) {
        if (!line.empty() && line[0] == '$' && line.find('=') != std::string::npos) {
            // A setting written: the simulator keeps it, as a controller would report it back.
            const size_t equals = line.find('=');
            double parsed = 0;
            if (python_float(line.substr(equals + 1), parsed) && std::isfinite(parsed)) settings_[line.substr(1, equals - 1)] = parsed;
            return true;
        }
        // The words as a controller reads them, in any order and spacing, with the modes the lines before have left.
        std::vector<std::pair<char, double>> words;
        double does = -1;  // G4, G10, G38.2 and the like, which take the line's axes for themselves
        for (const auto &word : words_of(upper(line))) {
            const double g = word.first == 'G' ? word.second : -1;
            if (g == 90 || g == 91) relative_ = g == 91;
            else if (g == 20 || g == 21) unit_ = g == 20 ? 25.4 : 1;
            else if (g == 4 || g == 10 || g == 28 || g == 30 || g == 38.2 || g == 53 || g == 92) does = g;
            else if (word.first != 'G') words.push_back(word);
        }
        for (auto &w : words)
            if (std::strchr("XYZ", w.first)) w.second *= unit_;
        if (does == 4 || does == 28 || does == 30) return true;
        std::vector<std::pair<std::string, double>> axes;
        for (const auto &w : words)
            if (std::strchr("XYZABC", w.first)) axes.emplace_back(std::string(1, static_cast<char>(std::tolower(w.first))), w.second);
        if (axes.empty()) return true;
        json position = position_;
        if (position.is_null()) {
            position = json::object();
            position["basis"] = "WPos";
            position["x"] = 0.0;
            position["y"] = 0.0;
            position["z"] = 0.0;
        }
        const auto word = [&](char letter, double &value) {
            for (const auto &w : words)
                if (w.first == letter) {
                    value = w.second;
                    return true;
                }
            return false;
        };
        const auto axis_index = [](const std::string &axis) { return axis == "x" ? 0 : axis == "y" ? 1 : axis == "z" ? 2 : -1; };
        const bool probes = does == 38.2, moves = does < 0 || does == 53;
        if (does == 53)
            for (auto &a : axes) {
                const int k = axis_index(a.first);
                if (k >= 0) a.second -= offset_[k];
            }
        else if (relative_ && (moves || probes))
            for (auto &a : axes)
                if (position.contains(a.first)) a.second += position[a.first].get<double>();
        const int probed = probes && axes.size() == 1 ? axis_index(axes[0].first) : -1;
        if (probed >= 0 && plate_.on) {
            // Machine coordinates of the cutter's tip, and of where the probing move would end.
            const double m[3] = {position["x"].get<double>() + offset_[0], position["y"].get<double>() + offset_[1],
                                 position["z"].get<double>() + offset_[2]};
            const double target = axes[0].second + offset_[probed];
            const double low[2] = {plate_.x - plate_.wall, plate_.y - plate_.wall};  // the plate's outer faces
            double contact = 0;
            bool touches = false;
            if (probed == 2) {
                // Down onto the plate's top, when the cutter is over the plate.
                const bool over = m[0] >= low[0] && m[0] <= plate_.x + 40 && m[1] >= low[1] && m[1] <= plate_.y + 40;
                contact = plate_.top;
                touches = over && m[2] >= contact && target <= contact;
            } else {
                // Sideways against an outer face: the tip is below the plate's top and beside its other span,
                // and the cutter's edge, a radius ahead of its centre, meets the face.
                const int other = 1 - probed;
                contact = low[probed] - plate_.radius;
                touches = m[2] < plate_.top && m[other] >= low[other] && m[other] <= (other == 0 ? plate_.x : plate_.y) + 40 &&
                          m[probed] <= contact && target >= contact;
            }
            if (!touches) {
                position[axes[0].first] = axes[0].second;
                position_ = position;
                return false;
            }
            position[axes[0].first] = contact - offset_[probed];
            double at[3] = {m[0], m[1], m[2]};
            at[probed] = contact;
            const std::string report = "[PRB:" + fixed(at[0], 3) + "," + fixed(at[1], 3) + "," + fixed(at[2], 3) + ":1]";
            probes_.push_back(report);
            log_.append(report);
            position_ = position;
            return true;
        }
        if (moves) {
            for (const auto &a : axes) position[a.first] = a.second;
        } else if (does == 10 || does == 92) {
            double l = 0, p = 0;
            if (does == 92 || (word('L', l) && l == 20 && word('P', p) && p == 1))
                for (const auto &a : axes) {
                    const int k = axis_index(a.first);
                    if (k >= 0) {
                        offset_[k] += position[a.first].get<double>() - a.second;
                        position[a.first] = a.second;
                    }
                }
        } else if (probes && axes.size() == 1 && axes[0].first == "z") {
            const double mx = position["x"].get<double>() + offset_[0], my = position["y"].get<double>() + offset_[1];
            const double height = surface(mx, my);
            if (axes[0].second + offset_[2] > height) {  // the move ends above the stock: no contact
                position["z"] = axes[0].second;
                position_ = position;
                return false;
            }
            position["z"] = height - offset_[2];
            const std::string report = "[PRB:" + fixed(mx, 3) + "," + fixed(my, 3) + "," + fixed(height, 3) + ":1]";
            probes_.push_back(report);
            log_.append(report);
        }
        position_ = position;
        return true;
    }

    std::string motion_status(const std::string &reported, double now) {
        // grblHAL waits for the tool of an M6 to be changed, and goes on with a cycle start, as from a hold.
        const std::string status = reported == "Tool" ? "Hold" : reported, motion = split(status, ':')[0];
        if (resume_requested_at_) {
            if (motion == "Run" || motion == "Idle") {
                resume_requested_at_.reset();
                paused_ = false;
            } else if (motion == "Hold" || motion == "Door") {
                // What it said before it heard the resume, or that it restores its spindle first (Door:3). Any other word
                // of the door is a new hold: it was opened before the machine ran.
                // So is a hold that stays: the machine's hold button was pressed as soon.
                const bool stays = (status == "Hold" || status == "Hold:0") && now - *resume_requested_at_ >= options_.timeout;
                const bool opened = stays || status == "Door:1" || status == "Door:2" || (status == "Door:0" && now - *resume_requested_at_ >= 1);
                if (!opened) return "Resuming";
                held_since_ = std::exchange(resume_requested_at_, std::nullopt);  // it has not moved since
                hold_requested_at_ = now;
            }
        }
        if (!active_ && motion == "Idle") {
            paused_ = false;
            hold_requested_at_.reset();
            held_since_.reset();
        }
        if ((motion == "Hold" || motion == "Door") && !paused_) {
            // A controller-panel feed hold, or its safety door, must also stop host transmission. So must one that
            // took hold as the job ended, or of an idle machine: Resume answers for it.
            paused_ = true;
            hold_requested_at_ = now;
        }
        if (paused_) {
            if (status == "Hold" || status == "Hold:0" || motion == "Door") {
                if (!held_since_) held_since_ = now;
            } else if (held_since_) {
                end_confirmed_hold(now);
                hold_requested_at_ = now;
            }
            if (hold_requested_at_ && (motion == "Idle" || motion == "Run") && !draining_) return "Hold requested";
        }
        if (status == "Door:0") return "Hold";  // closed again: the job can be resumed
        if (motion == "Door") return "Door open";
        return status == "Hold:1" ? "Decelerating" : motion;
    }

    void now_ready() {
        // It stands where one without homing counts from after it was switched on. A controller with a USB port of its own has
        // said its banner before this connection: work zero is then elsewhere on the machine than it was set.
        // One that reports work coordinates says only every so many reports where their zero is. Until then nobody can tell, and
        // it is not ready. Where it never says it, as Grbl can be built, work zero has to be set again.
        if (!placed_) {
            const bool told = !machine_position().empty();
            if (!told && position_count_ && ++unplaced_ <= kOffsetReports) return;
            if (told || position_count_) {
                placed_ = true;
                if ((!told || (at_start_ && !was_at_start_)) && settings_.contains("22") && settings_["22"] == json(0.0)) zero_.lose();
            }
        }
        ready_ = ever_ready_ = true;
    }

    // The oldest unanswered line is acknowledged.
    void acknowledged(double now) {
        const std::string answered = sent_.front();
        if (answered == "$I" && std::find(identification_.begin(), identification_.end(), "[FIRMWARE:grblHAL]") != identification_.end() &&
            !settings_.contains("376")) {
            static const std::regex axes(R"(\[AXS:[4-9]:XYZ[A-Z]+\])");
            if (std::any_of(identification_.begin(), identification_.end(), [](const std::string &row) { return std::regex_match(row, axes); }))
                init_remaining_.push_back("$376");
        }
        static const std::regex xpro(R"(\[MSG:Using machine:CNC_xPRO_V5_XYAZ_(?:NC|NO)\])");
        if (answered == "$I" && std::any_of(identification_.begin(), identification_.end(), [](const std::string &row) { return std::regex_match(row, xpro); })) {
            init_remaining_.push_back("$Spindle/Type");
            init_remaining_.push_back("$Laser/FullPower");
        }
        sent_.pop_front();
        in_flight_ -= std::min(in_flight_, answered.size() + 1);
        sent_at_ = now;
        if (answered == "$H" && hold_requested_at_) hold_requested_at_ = now;  // it looks at it only now
        if (answered == "$H") zero_.homed();
        else zero_.answered(answered);
        if (active_ && (answered == "$H" || answered == "$X") && recovering()) {
            // The operator has seen to what stopped the machine.
            stopped_by_.reset();
            notice_.reset();
            last_status_ = now;  // none came while it homed
            now_ready();
        }
        if (!active_ && !init_remaining_.empty()) {
            const std::string next = init_remaining_.front();
            init_remaining_.pop_front();
            send(next, now);
        }
        if (active_) {
            ++acked_;
            progress_ = std::min(99.0, 100.0 * static_cast<double>(acked_) / static_cast<double>(total_));
            if (queue_.empty() && sent_.empty()) {
                draining_ = true;
                idle_seen_ = false;
                drain_after_ = now;
                // Serial receive order is causal even when the platform monotonic clock returns the same
                // tick for both messages.
                drain_sequence_ = receive_sequence_;
                write("?");
            }
        }
    }

    void receive(const std::string &line) {
        const double now = options_.clock();
        ++receive_sequence_;
        log_.append(line);
        if (!line.empty() && line.front() == '<' && line.back() == '>' && line.size() >= 2) {
            const std::vector<std::string> parts = split(line.substr(1, line.size() - 2), '|');
            last_status_ = now;
            const std::string reported = split(parts[0], ':')[0];
            for (size_t i = 1; i < parts.size(); ++i) {
                const std::string &part = parts[i];
                static const char *names = "xyzabcuvw";
                if (starts(part, "MPos:") || starts(part, "WPos:")) {
                    const std::vector<double> values = millimetres(part);
                    if (values.size() >= 3 && values.size() <= 9) {
                        position_count_ = axes_ = static_cast<int>(values.size());
                        json position = json::object();
                        for (size_t k = 0; k < values.size(); ++k) position[std::string(1, names[k])] = values[k];
                        position["basis"] = part.substr(0, 4);
                        position_ = position;
                    } else {
                        position_count_ = 0;
                    }
                } else if (starts(part, "WCO:")) {
                    const std::vector<double> values = millimetres(part);
                    if (values.size() >= 3 && values.size() <= 9) {
                        work_offset_ = json::object();
                        for (size_t k = 0; k < values.size(); ++k) work_offset_[std::string(1, names[k])] = values[k];
                    }
                }
            }
            const std::vector<double> stands = machine_position();
            at_start_ = !stands.empty() && std::all_of(stands.begin(), stands.end(), [](double v) { return std::fabs(v) < 1e-6; });
            reported_ = reported == "Door" ? parts[0] : reported;
            if (reported == "Run" || reported == "Jog" || reported == "Home" || reported == "Check") moving_at_ = now;
            if (reported == "Alarm" && active_ && !recovering()) {
                fault("The controller went into alarm; job aborted");
                return;
            }
            // Stopped, and holding again since: its door was opened, or its hold button pressed. It reads no line then, not
            // even the question for its settings. Another reset ends that without moving anything, which '~' might.
            if (error_ && restarted_ && !active_ && (reported_ == "Hold" || reported_ == "Door:0") && now - restarted_at_ > 1) {
                forget_readback();
                soft_reset();
            }
            if (reported == "Alarm" && !ever_ready_) zero_.lose();  // locked before this connection: nothing says since when
            if (!error_ && !(reported == "Alarm" && recovering())) state_ = motion_status(parts[0], now);
            if (draining_ && reported == "Idle" && receive_sequence_ > drain_sequence_ && !error_) {
                // Grbl can report Idle between acknowledging the last move and starting it: one report that soon
                // after the acknowledgement is not enough.
                if (!idle_seen_ && now - drain_after_ < 0.05) {
                    idle_seen_ = true;
                    write("?");
                } else {
                    active_ = draining_ = paused_ = idle_seen_ = false;
                    single_.clear();
                    hold_requested_at_.reset();
                    held_since_.reset();
                    resume_requested_at_.reset();
                    progress_ = 100;
                }
            }
            if (readback() && !error_) now_ready();
        } else if (!line.empty() && line[0] == '$' && line.find('=') != std::string::npos) {
            const size_t equals = line.find('=');
            std::string key = line.substr(1, equals - 1);
            const std::string value = line.substr(equals + 1);
            if (lower(key) == "spindle/type") {
                spindle_type_ = upper(strip(value));
                return;
            }
            if (lower(key) == "laser/fullpower") key = "Laser/FullPower";
            const std::vector<std::string> words = split_space(value);
            double parsed = 0;
            if (!words.empty() && python_float(words[0], parsed)) {
                if (!std::isfinite(parsed)) {
                    fault("Nonfinite controller setting readback");
                    return;
                }
                settings_[key] = parsed;
                if (key == "13" && inches_ != (parsed != 0)) {
                    inches_ = parsed != 0;
                    position_ = work_offset_ = json();  // read in the other unit; the next reports give them again
                }
                zero_.reported(key, words[0], std::fabs(parsed) * 1e-6);
            } else {
                zero_.reported(key, strip(value), 0);  // a pin or a list of axes
            }
        } else if (line == "ok") {
            if (!sent_.empty()) acknowledged(now);
        } else if (starts(line, "[PRB:")) {
            if (active_ && probes_.size() < 1000) probes_.push_back(contact(line));
        } else if (starts(line, "error:")) {
            if (!sent_.empty() && !active_) {
                // A controller busy with something else is asked again; a query it does not know is passed over.
                if (sent_.front() == "$$") {
                    forget_readback();
                    ask_at_ = now + 2;
                } else {
                    acknowledged(now);
                }
            } else if (active_ && !single_.empty()) {
                // A jog or another command on its own that the controller refused: nothing is moving because of it.
                notice(explained(line));
                if (recovering()) error_ = std::exchange(stopped_by_, std::nullopt);
                clear();
                progress_ = 0;
                if (error_) state_ = "Stopped";
            } else {
                fault(explained(line));
            }
        } else if (starts(line, "ALARM:")) {
            // Alarms after which the firmware no longer knows where the machine is: a limit switch, a reset in
            // motion, and a homing cycle that failed.
            const long number = std::strtol(line.c_str() + 6, nullptr, 10);
            if (number == 1 || number == 3 || number >= 6) zero_.lose();
            const bool stopped = error_.has_value() && !reset_at_;
            fault(explained(line, firmware()));
            if (stopped && (number == 1 || number == 2)) {
                // A limit after the stop: the controller answers nothing until it is reset once more.
                forget_readback();
                soft_reset();
            }
        } else if (starts(line, "[VER:") || starts(line, "[OPT:") || starts(line, "[FIRMWARE:") || starts(line, "[AXS:") ||
                   starts(line, "[MSG:Using machine:")) {
            identification_.push_back(line);
            static const std::regex axes(R"(\[AXS:\d:(XYZ[A-Z]{0,6})\])");
            std::smatch named;
            if (std::regex_match(line, named, axes)) zero_.letters(named[1].str());
            if (identification_.size() > 8) identification_.erase(identification_.begin(), identification_.end() - 8);
            if (starts(line, "[OPT:")) {
                // [OPT:options,planner blocks,receive buffer]
                const std::vector<std::string> fields = split(line.substr(5, line.size() - 6), ',');
                double size = 0;
                if (fields.size() >= 3 && python_float(fields[2], size) && size >= 64 && size <= 65536)
                    window_ = std::min<size_t>(static_cast<size_t>(size) - 1, 1023);
            }
        } else if (starts(line, "Grbl") || starts(line, "FluidNC")) {
            banner_ = line.substr(0, 80);
            const bool restarted = active_ || ever_ready_;
            // After a reset of ours it still counts from the same place, or says otherwise with an alarm. After any
            // other start it counts from where it stands, until it is homed.
            if (!reset_at_) zero_.lose();
            zero_.reset();
            if (restarted && !error_) fault("Unexpected controller reset; check the machine, then use Unlock or Home");
            forget_readback();
            reset_at_.reset();
            restarted_ = true;
            restarted_at_ = now;
            turning_ = elsewhere_ = false;
            ask_at_ = now + 0.2;
        }
    }

    // Between two turns of the loop: true when the loop is to end. A test steps the loop through options_.wait.
    bool pause() {
        if (options_.wait) {
            if (options_.wait()) return true;
            stand_aside(waiting_);
        } else if (simulated_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } else {
            stand_aside(waiting_);  // reading the link is the loop's pause
        }
        return stop_;
    }

    void loop() {
        double polled = options_.clock();
        try {
            for (;;) {
                if (pause()) return;
                std::lock_guard<std::recursive_mutex> hold(m_);
                if (stop_) return;
                double now = options_.clock();
                if (simulated_) {
                    if (active_ && !paused_) {
                        if (!queue_.empty()) {
                            const std::string line = queue_.front();
                            queue_.pop_front();
                            log_.append(line);
                            if (!simulate(line)) {
                                // As Grbl does when a G38.2 probe ends without contact.
                                fault(explained("ALARM:5"));
                                continue;
                            }
                            ++acked_;
                            progress_ = std::min(99.0, static_cast<double>(acked_) / static_cast<double>(total_) * 100);
                        } else {
                            active_ = false;
                            plate_.on = false;
                            state_ = "Idle";
                            progress_ = 100;
                        }
                    }
                    continue;
                }
                repeat_reset(now);
                repeat_hold(now);
                if (ask_at_ && now > *ask_at_ && !at_work(now)) {
                    ask_at_.reset();
                    send("$$", now);
                }
                if (!link_) return;
                partial_ += link_->readline();
                now = options_.clock();
                // An overdue reply cannot revive a lost link or confirm a late hold.
                check_timeouts(now);
                if (!partial_.empty() && (partial_.back() == '\n' || partial_.size() > 512)) {
                    const std::string line = strip(ascii(std::exchange(partial_, std::string())));
                    if (!line.empty()) receive(line);
                }
                if (now - polled > 0.25) {
                    write("?");
                    polled = now;
                }
                while (active_ && !paused_ && !queue_.empty() && !error_ && may_send()) {
                    const std::string line = queue_.front();
                    queue_.pop_front();
                    send(line, now);
                }
            }
        } catch (const std::exception &e) {
            std::lock_guard<std::recursive_mutex> hold(m_);
            error_.reset();  // nothing sent now can reach it: this is what the operator has to know
            at_start_ = at_start_ && !active_;  // it may have moved since its last report
            fault(std::string("Serial connection failed: ") + e.what());
            connected_ = false;
        }
    }

    MachineOptions options_;
    std::vector<std::string> queries_;
    std::recursive_mutex m_;
    std::atomic<int> waiting_{0};
    std::deque<std::string> init_remaining_;
    std::optional<double> ask_at_;  // when to ask for the settings, after a connection or a reset
    std::optional<double> reset_at_;  // when a reset was sent that no banner has confirmed
    int resets_left_ = 0;
    bool restarted_ = false;        // its banner has come, and nothing has been started since
    double restarted_at_ = 0;
    bool ever_ready_ = false;       // a banner before that is the boot, after it an unexpected reset
    std::vector<std::string> identification_;
    std::optional<std::string> banner_, spindle_type_, error_, notice_, stopped_by_;
    long long notices_ = 0;
    std::deque<std::string> sent_;  // lines the controller has not answered, oldest first
    size_t in_flight_ = 0, window_ = kWindow;
    std::string partial_, reported_, single_;  // single_: the command that is running on its own ($H, a jog)
    bool strict_ = false, idle_seen_ = false;
    WorkZero zero_;
    int axes_ = 3;  // as many as its last whole report had
    bool at_start_ = false, was_at_start_ = false;  // its last report gave 0 on X, Y and Z; that of the connection before
    bool placed_ = false;  // it was looked at, once in a connection, whether it stands there
    static constexpr int kOffsetReports = 32;  // Grbl says where work zero is every 10 reports, and every 30 while it moves
    int unplaced_ = 0;                         // reports of this connection that did not say enough to tell
    json work_offset_;
    double moving_at_ = 0;  // when the controller last said it was moving
    int position_count_ = 0;
    bool inches_ = false;  // $13=1
    bool turning_ = false;  // the spindle or laser may be on, since a connection that broke off too
    bool elsewhere_ = false;  // a macro left it in the coordinates of G55 to G59
    std::unique_ptr<Link> link_;
    std::thread thread_;
    std::atomic<bool> stop_{false}, ended_{true};
    bool connected_ = false, simulated_ = false, active_ = false, paused_ = false, draining_ = false, ready_ = false;
    std::string state_ = "Disconnected";
    json position_;
    json settings_ = json::object();
    Log log_;
    std::deque<std::string> queue_;
    double sent_at_ = 0, last_status_ = 0, drain_after_ = 0, progress_ = 0;
    long total_ = 0, acked_ = 0, receive_sequence_ = 0, drain_sequence_ = 0;
    double hold_sent_at_ = 0;
    std::optional<double> hold_requested_at_, held_since_, resume_requested_at_;
    std::vector<std::string> probes_;
    double offset_[3] = {0, 0, 0};
    bool relative_ = false;  // the simulator's distance mode (G91)
    double unit_ = 1;        // the millimetres of its unit: 25.4 after G20
    struct {
        bool on = false;
        double x = 0, y = 0, top = 0, thickness = 0, wall = 0, radius = 0;
    } plate_;  // the simulator's touch plate: the stock corner under it and its top, in machine coordinates
};

// ---- Marlin -------------------------------------------------------------------------------------------------

class Marlin : public Machine {
public:
    static constexpr long kMaxLines = 200000;
    static constexpr int kMaxResends = 3;
    static constexpr double kQueryTimeout = 3;

    Marlin(const MachineOptions &options, double boot_delay) : options_(options), boot_delay_(boot_delay) {
        if (!options_.clock) options_.clock = monotonic_seconds;
    }
    ~Marlin() override { disconnect(); }

    Json ports() override {
        json out = json::array();
        for (const PortInfo &p : options_.ports()) {
            json port = json::object();
            port["device"] = p.device;
            port["description"] = p.description;
            out.push_back(port);
        }
        return out;
    }

    Json status() override {
        Turn hold(m_, waiting_);
        json out = json::object();
        out["connected"] = connected_;
        out["simulated"] = simulated_;
        out["state"] = state_;
        out["error"] = opt(error_);
        out["position_lost"] = !simulated_ && zero_.unknown(zero_.marlin_axes()) != 0;
        out["zero_axes"] = simulated_ ? std::string("XYZ") : zero_.to_set(zero_.marlin_axes());
        out["position"] = json();
        out["settings"] = json::object();
        out["readback"] = readback_;
        out["ready"] = ready_;
        out["progress"] = progress_json(progress_);
        out["active"] = active_;
        out["log"] = log_.to_json();
        out["protocol"] = "marlin";
        out["notes"] =
            "Host pause lets buffered motion drain. Position is not polled. Completion uses M400. M112 immediacy depends on firmware; "
            "use the hardware emergency stop when needed.";
        return out;
    }

    static std::string frame(long number, const std::string &line) {
        const std::string payload = "N" + std::to_string(number) + " " + line;
        unsigned checksum = 0;
        for (const unsigned char c : payload) checksum ^= c;
        return payload + "*" + std::to_string(checksum) + "\n";
    }

    void connect(const std::string &port) override {
        if (port != "simulator") {
            bool listed = false;
            for (const PortInfo &p : options_.ports()) listed = listed || p.device == port;
            if (!listed) throw ValueError("Select an available USB serial port");
        }
        disconnect();
        Turn hold(m_, waiting_);
        simulated_ = port == "simulator";
        error_.reset();
        stops_left_ = 0;
        number_ = 0;
        progress_ = 0;
        acked_ = total_ = 0;
        zero_.lose();  // G92 does not outlive a restart, and opening the port restarts most boards
        receive_buffer_.clear();
        readback_ = json::object();
        report_ = json::object();
        sim_ = Simulated();
        if (simulated_) {
            // The simulator's settings, as a firmware's M503 report would have given them on connecting.
            const char *names[3] = {"M92", "M203", "M201"};
            for (int row = 0; row < 3; ++row) {
                json values = json::object();
                for (int k = 0; k < 3; ++k) values[std::string(1, "XYZ"[k])] = sim_.settings[row][k];
                report_[names[row]] = values;
            }
        }
        queries_.clear();
        if (!simulated_) queries_ = {"M115", "M211", "M503"};
        // A connection that broke off in a job: the firmware may still carry out the moves it held. M400 ends with them.
        if (!simulated_ && broken_off_) queries_.push_front("M400");
        ready_ = simulated_;
        state_ = simulated_ ? "Idle" : "Connecting";
        if (!simulated_) {
            try {
                link_ = options_.open(port);
            } catch (const std::exception &e) {
                state_ = "Disconnected";
                throw RuntimeError(std::string("Cannot open serial port: ") + e.what());
            }
        }
        connected_ = true;
        initialized_ = simulated_;
        since_ = options_.clock();
        stop_ = false;
        ended_ = false;
        thread_ = std::thread([this] {
            loop();
            ended_ = true;
        });
    }

    // As Grbl's: the port stays open until the firmware has halted, or has said something after the M5.
    void disconnect() override {
        long asked = 0;
        bool awaited = false;
        {
            Turn hold(m_, waiting_);
            if (link_ && connected_) {
                asked = heard_;
                try {
                    if (active_) error_.reset(), fault("Disconnected during a job; M112 sent");
                    else if (turning_ && !error_) write("M5\n"), awaited = true, turning_ = false;  // left on by a macro
                } catch (...) {
                }
            }
        }
        if (thread_.get_id() != std::this_thread::get_id())
            within(2.5, [&] {
                Turn hold(m_, waiting_);
                return ended_ || !link_ || !connected_ || (stops_left_ <= 0 && (!awaited || heard_ != asked));
            });
        {
            Turn hold(m_, waiting_);
            stop_ = true;
            if (link_) {
                try {
                    link_->close();
                } catch (...) {
                }
                link_.reset();
            }
            connected_ = ready_ = false;
            state_ = "Disconnected";
            clear();
        }
        if (thread_.joinable() && thread_.get_id() != std::this_thread::get_id()) thread_.join();
    }

    void start(const std::vector<std::string> &given) override {
        Turn hold(m_, waiting_);
        idle();
        if (given.empty() || static_cast<long>(given.size()) > kMaxLines) throw ValueError("Job must contain 1\xe2\x80\x93" "200000 lines");
        static const std::regex numbered(R"(\s*[Nn]\d.*)"), renumber(R"(\s*[Mm]0*110(?:\D.*|$))");
        for (const std::string &s : given) {
            const bool printable = std::all_of(s.begin(), s.end(), [](char c) { return c >= 32 && c <= 126; });
            if (s.size() > 78 || !printable || s.find_first_of("*()\\\"") != std::string::npos || std::regex_match(s, numbered) ||
                std::regex_match(s, renumber))
                throw ValueError("Invalid or pre-numbered G-code line");
        }
        std::vector<std::string> lines;
        for (const std::string &s : given) {
            const std::string bare = strip(s.substr(0, s.find(';')));
            if (!bare.empty()) lines.push_back(bare);
        }
        if (lines.empty()) throw ValueError("Job contains no commands");
        queue_.clear();
        for (const std::string &s : lines) queue_.emplace_back(s, "job");
        queue_.emplace_back("M400", "finish");
        total_ = static_cast<long>(lines.size());
        acked_ = 0;
        progress_ = 0;
        active_ = true;
        state_ = "Run";
    }

    void command(const std::string &action, const Json &fields) override {
        Turn hold(m_, waiting_);
        if (!connected_) throw RuntimeError("Connect first");
        if (action == "reset") {
            error_.reset();  // every Stop is sent
            fault("M112 emergency abort requested");
            return;
        }
        if (action == "hold") {
            if (!active_ || error_) throw RuntimeError("No active job to pause");
            paused_ = true;
            state_ = "Hold";
            log_.append("Host paused; buffered motion may continue");
            return;
        }
        if (action == "resume") {
            if (!active_ || !paused_ || !ready_ || error_) throw RuntimeError("No resumable held job");
            paused_ = false;
            state_ = "Run";
            return;
        }
        idle();
        if (action == "jog") {
            const auto field = [&](const char *name) -> const json * {
                const auto found = fields.find(name);
                return found == fields.end() ? nullptr : &*found;
            };
            double distance = 0, feed = 0;
            if (!python_float(field("distance"), distance) || !python_float(field("feed"), feed))
                throw ValueError("Invalid jog distance/feed");
            const json *axis = field("axis");
            if (!axis || !(axis->is_string() && (*axis == json("X") || *axis == json("Y") || *axis == json("Z"))) || !std::isfinite(distance) ||
                !std::isfinite(feed) || !(0 < std::fabs(distance) && std::fabs(distance) <= 10) || !(0 < feed && feed <= 1000))
                throw ValueError("Jog requires XYZ, at most 10 mm and 1000 mm/min");
            start({"G21", "G91", "G1 " + axis->get<std::string>() + fixed(distance, 3) + " F" + fixed(feed, 1), "G90"});
        } else if (action == "home") {
            start({"G28"});
        } else if (action == "zero") {
            std::string line = "G92";
            for (const char axis : simulated_ ? std::string("XYZ") : zero_.to_set(zero_.marlin_axes())) line += std::string(" ") + axis + "0";
            start({line});
        } else {
            throw ValueError("Unsupported Marlin command");
        }
    }

    std::string zeroing() const override { return "G92"; }

    void start_checked(const std::vector<std::string> &lines) override {
        Turn hold(m_, waiting_);
        start(lines);
        strict_ = true;
    }

    // The settings of the last M503 report, by command and axis letter, and the simulator's work position.
    Json setup_report() override {
        Turn hold(m_, waiting_);
        json out = json::object();
        out["settings"] = report_;
        if (simulated_ && connected_) {
            json at = json::array();
            for (int k = 0; k < 3; ++k) at.push_back(round3(sim_.at[k]));
            out["position"] = at;
        }
        return out;
    }

    // The simulator's touch plate, placed as the Grbl simulator's is: its left face 12.5 mm to the left of the
    // cutter, its front face 9.5 mm in front and its top 7.3 mm below, wherever the cutter was left.
    void expect_touch_plate(double thickness, double wall, double radius) override {
        Turn hold(m_, waiting_);
        if (!simulated_) return;
        sim_.plate = true;
        sim_.plate_x = sim_.at[0] + sim_.origin[0] - 12.5 + wall;
        sim_.plate_y = sim_.at[1] + sim_.origin[1] - 9.5 + wall;
        sim_.plate_top = sim_.at[2] + sim_.origin[2] - 7.3;
        sim_.wall = wall;
        sim_.radius = radius;
        (void)thickness;
    }

private:
    struct Pending {
        long number;
        std::string framed, kind, line;
    };

    // The simulated machine: enough of Marlin to follow a zeroing program and a settings report.
    struct Simulated {
        double at[3] = {0, 0, 0};      // the position as the firmware reports it (after G92)
        double origin[3] = {0, 0, 0};  // what G92 has taken off: machine = at + origin
        bool relative = false, plate = false;
        double plate_x = 0, plate_y = 0, plate_top = 0, wall = 0, radius = 0;
        // M92 steps per unit, M203 maximum feed in units a second, M201 maximum acceleration.
        double settings[3][3] = {{80, 80, 400}, {500, 500, 5}, {3000, 3000, 100}};
    } sim_;

    static int setting_row(const std::string &code) { return code == "M92" ? 0 : code == "M203" ? 1 : code == "M201" ? 2 : -1; }

    // The replies of the simulated firmware to one line, before its ok; an "Error:" reply stands in place of the ok.
    std::vector<std::string> simulate(const std::string &line) {
        // As Marlin reads it: the line's first word is the command, however it is spaced, and what follows belongs to it.
        const std::vector<std::pair<char, double>> words = words_of(upper(line));
        if (words.empty()) return {};
        char code_text[40];
        std::snprintf(code_text, sizeof code_text, "%c%g", words[0].first, words[0].second);
        const std::string code = code_text;
        double value[3] = {0, 0, 0};
        bool has[3] = {false, false, false};
        for (size_t i = 1; i < words.size(); ++i) {
            const size_t k = std::string("XYZ").find(words[i].first);
            if (k == std::string::npos) continue;
            value[k] = words[i].second;
            has[k] = true;
        }
        if (code == "G91" || code == "G90") {
            sim_.relative = code == "G91";
        } else if (code == "G0" || code == "G1" || code == "G2" || code == "G3") {
            for (int k = 0; k < 3; ++k)
                if (has[k]) sim_.at[k] = sim_.relative ? sim_.at[k] + value[k] : value[k];
        } else if (code == "G92") {
            for (int k = 0; k < 3; ++k)
                if (has[k]) {
                    sim_.origin[k] += sim_.at[k] - value[k];
                    sim_.at[k] = value[k];
                }
        } else if (code == "G28") {
            const bool all = line.find_first_of("XYZxyz") == std::string::npos;
            for (int k = 0; k < 3; ++k)
                if (all || line.find("XYZ"[k]) != std::string::npos) sim_.at[k] = 0, sim_.origin[k] = 0;
        } else if (code == "G38.2") {
            int probed = -1, count = 0;
            for (int k = 0; k < 3; ++k)
                if (has[k]) probed = k, ++count;
            bool touches = false;
            double contact = 0;
            if (count == 1 && sim_.plate) {
                const double m[3] = {sim_.at[0] + sim_.origin[0], sim_.at[1] + sim_.origin[1], sim_.at[2] + sim_.origin[2]};
                const double target = (sim_.relative ? sim_.at[probed] + value[probed] : value[probed]) + sim_.origin[probed];
                const double low[2] = {sim_.plate_x - sim_.wall, sim_.plate_y - sim_.wall};  // the plate's outer faces
                if (probed == 2) {
                    const bool over = m[0] >= low[0] && m[0] <= sim_.plate_x + 40 && m[1] >= low[1] && m[1] <= sim_.plate_y + 40;
                    contact = sim_.plate_top;
                    touches = over && m[2] >= contact && target <= contact;
                } else {
                    const int other = 1 - probed;
                    contact = low[probed] - sim_.radius;
                    touches = m[2] < sim_.plate_top && m[other] >= low[other] && m[other] <= (other == 0 ? sim_.plate_x : sim_.plate_y) + 40 &&
                              m[probed] <= contact && target >= contact;
                }
                if (!touches) sim_.at[probed] = target - sim_.origin[probed];
            }
            if (!touches) return {"Error:Failed to reach target"};
            sim_.at[probed] = contact - sim_.origin[probed];
        } else if (setting_row(code) >= 0) {
            for (int k = 0; k < 3; ++k)
                if (has[k]) sim_.settings[setting_row(code)][k] = value[k];
        } else if (code == "M503") {
            std::vector<std::string> out;
            const char *names[3] = {"M92", "M203", "M201"};
            for (int row = 0; row < 3; ++row)
                out.push_back(std::string("echo:  ") + names[row] + " X" + fixed(sim_.settings[row][0], 3) + " Y" + fixed(sim_.settings[row][1], 3) +
                              " Z" + fixed(sim_.settings[row][2], 3));
            return out;
        } else if (code == "M500") {
            return {"echo:Settings Stored"};
        }
        return {};
    }

    void write(const std::string &data) {
        if (link_) link_->write(data);
    }

    void clear() {
        queue_.clear();
        pending_.reset();
        resend_handshake_ = false;
        active_ = paused_ = false;
        strict_ = false;
    }

    // Stops the firmware and keeps the first reason: a firmware that is stopped says so with an error of its own.
    void fault(const std::string &message) {
        if (error_) {
            log_.append(message);
            return;
        }
        error_ = message + "; reconnect required. Motion stop is not confirmed.";
        log_.append(*error_);
        ready_ = false;
        state_ = "Fault";
        clear();
        stops_left_ = 3;
        halt();
    }

    // M112 on a line of its own: a line before it whose end was lost on the way would swallow it. Sent again until the
    // firmware says that it has halted.
    void halt() {
        stopped_at_ = options_.clock();
        try {
            write("\n");
            write("M112\n");
        } catch (...) {
        }
    }

    void idle() {
        if (!connected_ || !ready_ || error_) throw RuntimeError("Controller not ready; reconnect after resolving faults");
        if (active_ || pending_ || state_ != "Idle") throw RuntimeError("Controller must be idle");
    }

    void send(const std::string &line, const std::string &kind) {
        const long number = number_++;
        turning_ = turning(line, turning_);
        pending_ = Pending{number, frame(number, line), kind, line};
        resends_ = 0;
        resend_handshake_ = false;
        sent_at_ = options_.clock();
        write(pending_->framed);
        log_.append("> N" + std::to_string(number) + " " + line);
    }

    static double round3(double value) {
        double out = 0;
        return text::rounded(value, 3, out) ? out : std::round(value * 1000) / 1000;
    }

    // _note: what a reply to M115, M211 or M503 says about the machine.
    void note(const std::string &line) {
        static const std::regex firmware(R"(FIRMWARE_NAME:(.+?)(?=\s+[A-Z_]+:|$))"), machine(R"(MACHINE_TYPE:(\S+))");
        std::smatch found;
        if (std::regex_search(line, found, firmware)) {
            readback_["firmware"] = strip(found[1].str()).substr(0, 80);
            std::smatch type;
            if (std::regex_search(line, type, machine)) readback_["machine_type"] = type[1].str().substr(0, 40);
        }
        const std::string number = R"((-?\d+(?:\.\d*)?))";
        static const std::regex endstops(R"(Soft endstops:\s*(ON|OFF))", std::regex::icase);
        if (std::regex_search(line, found, endstops)) {
            readback_["soft_endstops"] = upper(found[1].str()) == "ON";
            static const std::regex limits(R"(Min:\s*X)" + number + R"(\s*Y)" + number + R"(\s*Z)" + number + R"(\s*Max:\s*X)" + number +
                                           R"(\s*Y)" + number + R"(\s*Z)" + number);
            std::smatch range;
            if (std::regex_search(line, range, limits)) {
                json travel = json::array();
                for (int k = 0; k < 3; ++k) travel.push_back(round3(std::strtod(range[4 + k].str().c_str(), nullptr) - std::strtod(range[1 + k].str().c_str(), nullptr)));
                readback_["travel"] = travel;
            }
        }
        // A line of the settings report: the command and its values by letter, as a setup tool shows them.
        static const std::regex setting(R"(\b(M92|M201|M203)((?:\s+[A-Z]-?\d+(?:\.\d*)?)+))"), each(R"(([A-Z])(-?\d+(?:\.\d*)?))");
        if (std::regex_search(line, found, setting)) {
            json values = json::object();
            const std::string rest = found[2].str();
            for (std::sregex_iterator it(rest.begin(), rest.end(), each), end; it != end; ++it)
                values[(*it)[1].str()] = std::strtod((*it)[2].str().c_str(), nullptr);
            report_[found[1].str()] = values;
            if (found[1].str() == "M92")
                for (std::sregex_iterator it(rest.begin(), rest.end(), each), end; it != end; ++it) zero_.reported_steps((*it)[1].str()[0], (*it)[2].str());
        }
        static const std::regex rates(R"(\bM203\s+X)" + number + R"(\s+Y)" + number + R"(\s+Z)" + number);
        if (std::regex_search(line, found, rates)) {
            json feeds = json::array();
            for (int k = 1; k <= 3; ++k) feeds.push_back(round3(std::strtod(found[k].str().c_str(), nullptr) * 60));  // units a second
            readback_["max_feed"] = feeds;
        }
    }

    void queries_done() {
        queries_.clear();
        ready_ = true;
        state_ = "Idle";
    }

    void receive(const std::string &line) {
        log_.append(line);
        static const std::regex resend(R"(^(?:Resend:\s*|rs\s+N?)(\d+)\b.*)", std::regex::icase);
        std::smatch found;
        if (std::regex_match(line, found, resend)) {
            const long number = std::strtol(found[1].str().c_str(), nullptr, 10);
            // The first line may have joined onto the rest of one from before this connection: whichever number the firmware asks
            // for, that line sets its count and moves nothing.
            if (!pending_ || (number != pending_->number && pending_->kind != "init") || resends_ >= kMaxResends) {
                fault("Unsupported or excessive resend; refusing to replay acknowledged motion");
                return;
            }
            ++resends_;
            sent_at_ = options_.clock();
            // Marlin flush_and_request_resend emits Resend then an extra ok. That ok is NOT acknowledgement of the
            // retransmitted command.
            resend_handshake_ = true;
            return;
        }
        const std::string low = lower(line);
        if (low.find("halted") != std::string::npos || low.find("kill() called") != std::string::npos) stops_left_ = 0;
        // Marlin reports checksum/sequence errors before requesting a resend.
        if (starts(low, "error:")) {
            if (low.find("checksum") != std::string::npos || low.find("line number") != std::string::npos ||
                low.find("no line number") != std::string::npos)
                return;  // A matching resend must arrive before the ordinary timeout.
            if (pending_ && pending_->kind == "query") return;  // A firmware without this report still works.
            fault(line);
            return;
        }
        if (strict_ && low.find("unknown command") != std::string::npos && !(pending_ && pending_->line == "M5")) {
            fault("The firmware does not know a command this program depends on (" + line.substr(0, 60) + ")");
            return;
        }
        if (starts(low, "echo:busy: processing")) {
            // Marlin says so every two seconds while a command waits: for room in the planner, for the moves
            // before it or for its own end. It is working, not lost.
            sent_at_ = options_.clock();
            return;
        }
        if (starts(low, "!!") || starts(low, "echo:busy: paused for user")) {
            fault(line);
            return;
        }
        if (low == "start") {
            stops_left_ = 0;
            turning_ = broken_off_ = false;
            if (!ready_ && !error_ && (!pending_ || pending_->kind == "init" || pending_->kind == "query")) {
                // It has only now left its bootloader, and has not heard what was sent to it: nothing but questions.
                pending_.reset();
                resend_handshake_ = initialized_ = false;
                queries_ = {"M115", "M211", "M503"};
                number_ = 0;
                since_ = options_.clock();
                return;
            }
            if (ready_ || pending_) fault("Unexpected firmware restart");
            return;
        }
        static const std::regex ok(R"(^ok(?:\s.*|$))", std::regex::icase);
        if (!std::regex_match(line, ok) || !pending_) {
            if (pending_ && (pending_->kind == "query" || pending_->line == "M503")) note(line);
            return;
        }
        if (resend_handshake_) {
            resend_handshake_ = false;
            sent_at_ = options_.clock();
            write(pending_->framed);
            return;
        }
        static const std::regex acknowledged(R"(\bN(\d+)\b)", std::regex::icase);
        if (std::regex_search(line, found, acknowledged) && std::strtol(found[1].str().c_str(), nullptr, 10) != pending_->number) {
            fault("Acknowledgement line number mismatch");
            return;
        }
        const std::string kind = pending_->kind;
        static const std::regex homes(R"(G0*28(?:[^.\d].*|$))");
        if (std::regex_match(pending_->line, homes)) zero_.forgotten(pending_->line);
        else zero_.answered(pending_->line);
        pending_.reset();
        if (kind == "init" || kind == "query") {
            if (!queries_.empty()) {
                const std::string next = queries_.front();
                queries_.pop_front();
                send(next, next == "M400" ? "init" : "query");
            } else {
                broken_off_ = false;
                queries_done();
            }
        } else if (kind == "finish") {
            strict_ = false;
            active_ = paused_ = false;
            progress_ = 100;
            state_ = "Idle";
        } else {
            ++acked_;
            progress_ = std::min(99.0, 100.0 * static_cast<double>(acked_) / static_cast<double>(total_));
        }
    }

    bool pause() {
        if (options_.wait) {
            if (options_.wait()) return true;
            stand_aside(waiting_);
        } else if (simulated_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } else {
            stand_aside(waiting_);  // reading the link is the loop's pause
        }
        return stop_;
    }

    // How long a command may go without a word from the firmware. One that ends with the motion before it, or
    // with a motion of its own, gets longer: a firmware built without the "busy" messages says nothing meanwhile.
    double patience() const {
        static const std::regex slow(R"((?:G0*28|G0*4|G38\.\d|M0*400|M0*[345])(?:\s.*|$))");
        return std::regex_match(pending_->line, slow) ? std::max(options_.timeout, 300.0) + marlin_dwell_of(pending_->line) : options_.timeout;
    }

    void loop() {
        try {
            for (;;) {
                if (pause()) return;
                std::lock_guard<std::recursive_mutex> hold(m_);
                if (stop_) return;
                const double now = options_.clock();
                if (!simulated_) {
                    if (!link_) return;
                    receive_buffer_ += link_->readline(257);
                    if (receive_buffer_.size() > 256) {
                        if (pending_ && pending_->kind == "query") note(ascii(receive_buffer_));  // what was read is kept
                        else fault("Oversized firmware response");
                        receive_buffer_.clear();
                    } else if (!receive_buffer_.empty() && receive_buffer_.back() == '\n') {
                        ++heard_;
                        receive(strip(ascii(receive_buffer_)));
                        receive_buffer_.clear();
                    }
                    if (!initialized_ && !error_ && now - since_ >= boot_delay_) {
                        send("M110 N0", "init");
                        initialized_ = true;
                    }
                } else if (pending_) {
                    bool refused = false;
                    for (const std::string &reply : simulate(pending_->line)) {
                        refused = refused || starts(reply, "Error:");
                        receive(reply);
                        if (!pending_) break;
                    }
                    if (pending_ && !refused) receive("ok");
                }
                if (pending_ && pending_->kind == "query" && now - sent_at_ > kQueryTimeout) {
                    // The machine is usable without its reports; say so and carry on.
                    log_.append("The firmware did not report its settings");
                    pending_.reset();
                    queries_done();
                }
                if (pending_ && now - sent_at_ > patience())
                    fault(pending_->kind == "init" ? "The firmware did not answer. Check the port. After a stop it has to be reset, or switched off and on, first"
                                                   : "Acknowledgement/completion timeout");
                if (error_ && stops_left_ > 0 && now - stopped_at_ >= 0.5) {
                    --stops_left_;
                    halt();
                }
                if (active_ && !paused_ && !pending_ && !queue_.empty() && !error_) {
                    const auto next = queue_.front();
                    queue_.pop_front();
                    send(next.first, next.second);
                }
            }
        } catch (const std::exception &e) {
            std::lock_guard<std::recursive_mutex> hold(m_);
            error_.reset();
            broken_off_ = broken_off_ || active_;
            fault(std::string("Serial connection failed: ") + e.what());
            connected_ = false;
        }
    }

    MachineOptions options_;
    double boot_delay_;
    std::recursive_mutex m_;
    std::atomic<int> waiting_{0};
    WorkZero zero_;
    std::thread thread_;
    std::atomic<bool> stop_{false}, ended_{true};
    std::unique_ptr<Link> link_;
    bool connected_ = false, simulated_ = false, ready_ = false, active_ = false, paused_ = false, resend_handshake_ = false;
    std::string state_ = "Disconnected";
    std::optional<std::string> error_;
    json readback_ = json::object(), report_ = json::object();
    bool strict_ = false;  // an unknown command ends the program (start_checked)
    std::deque<std::string> queries_;
    Log log_;
    std::deque<std::pair<std::string, std::string>> queue_;
    std::optional<Pending> pending_;
    long number_ = 0, total_ = 0, acked_ = 0;
    double progress_ = 0, sent_at_ = 0;
    int resends_ = 0, stops_left_ = 0;
    long heard_ = 0;  // the lines it has said
    bool turning_ = false;  // the spindle or laser may be on
    bool broken_off_ = false;  // a job was running when the link was lost
    bool initialized_ = false;  // the line numbers were begun, boot_delay_ after since_: the connection, or its "start"
    double since_ = 0;
    double stopped_at_ = 0;  // when M112 was last sent
    std::string receive_buffer_;
};

}  // namespace

std::unique_ptr<Machine> grbl_machine(const MachineOptions &options, std::vector<std::string> queries) {
    return std::make_unique<Grbl>(options, std::move(queries));
}

std::unique_ptr<Machine> marlin_machine(const MachineOptions &options, double boot_delay) {
    return std::make_unique<Marlin>(options, boot_delay);
}

}  // namespace server
}  // namespace kerfkite
