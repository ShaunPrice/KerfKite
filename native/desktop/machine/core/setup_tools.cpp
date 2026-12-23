#include "setup_tools.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "words.hpp"

namespace kerfkite {
namespace desktop {
namespace machine {

namespace {
const char *kMacros = "kerfkite-macros/1";
}

std::string setting_name(int number) {
    static const std::map<int, const char *> names = {
        {0, "Step pulse time · µs"}, {1, "Step idle delay · ms"}, {2, "Step pulse invert · mask"}, {3, "Step direction invert · mask"}, {4, "Invert step enable pin"},
        {5, "Invert limit pins"}, {6, "Invert probe pin"}, {10, "Status report options · mask"}, {11, "Junction deviation · mm"}, {12, "Arc tolerance · mm"},
        {13, "Report in inches"}, {20, "Soft limits"}, {21, "Hard limits"}, {22, "Homing cycle"}, {23, "Homing direction invert · mask"},
        {24, "Homing locate feed · mm/min"}, {25, "Homing search feed · mm/min"}, {26, "Homing switch debounce · ms"}, {27, "Homing pull-off · mm"},
        {30, "Maximum spindle speed · rev/min"}, {31, "Minimum spindle speed · rev/min"}, {32, "Laser mode"}, {100, "X steps per mm"}, {101, "Y steps per mm"},
        {102, "Z steps per mm"}, {110, "X maximum rate · mm/min"}, {111, "Y maximum rate · mm/min"}, {112, "Z maximum rate · mm/min"},
        {120, "X acceleration · mm/s²"}, {121, "Y acceleration · mm/s²"}, {122, "Z acceleration · mm/s²"}, {130, "X maximum travel · mm"},
        {131, "Y maximum travel · mm"}, {132, "Z maximum travel · mm"}};
    const auto found = names.find(number);
    return found == names.end() ? std::string() : found->second;
}

Calibration calibrate(double steps, double commanded, double measured) {
    number(steps, "Current steps per mm", .001, 100000);
    number(commanded, "Commanded distance", 1, 5000);
    number(measured, "Measured distance", .01, 5000);
    const double next = steps * commanded / measured, change = (next / steps - 1) * 100;
    // A correction beyond a fifth is more likely a mistaken measurement or a wrong pulley than a calibration.
    if (std::fabs(change) > 20)
        throw ValueError("That would change the steps per mm by " + fixed(change, 1) + "%. Check the measurement: a calibration corrects a few per cent at most");
    return {rounded(next, 3), rounded(change, 3)};
}

Surfacing surfacing(double width, double height, double diameter, double stepover) {
    const double w = number(width, "Surfacing width", 1, 5000), h = number(height, "Surfacing height", 1, 5000), d = number(diameter, "Cutter diameter", 1, 150),
                 over = number(stepover, "Stepover", .1, 150);
    if (over > d) throw ValueError("The stepover must not be more than the cutter diameter, or strips are left uncut");
    const double r = d / 2;
    if (w < d || h < d) throw ValueError("The area is smaller than the cutter");
    const bool along = w >= h;
    const double span = (along ? h : w) - d, reach = (along ? w : h) - r;
    const int passes = std::max(1, static_cast<int>(std::ceil(span / over - 1e-9))) + 1;
    const double pitch = span / (passes - 1);
    Surfacing out{{}, passes, rounded(pitch, 4)};
    for (int i = 0; i < passes; ++i) {
        const double across = r + pitch * i;
        for (const double end : {i % 2 ? reach : r, i % 2 ? r : reach}) out.path.push_back(along ? std::vector<double>{end, across} : std::vector<double>{across, end});
    }
    // Once round the edge leaves a clean boundary whichever way the last pass ended.
    const std::vector<double> last = out.path.back(), ring[4] = {{r, r}, {w - r, r}, {w - r, h - r}, {r, h - r}};
    size_t start = 0;
    double best = INFINITY;
    for (size_t i = 0; i < 4; ++i) {
        const double distance = std::hypot(ring[i][0] - last[0], ring[i][1] - last[1]);
        if (distance < best) best = distance, start = i;
    }
    for (size_t k = 0; k <= 4; ++k) {
        const std::vector<double> &p = ring[(start + k) % 4], &from = out.path.back();
        if (std::hypot(p[0] - from[0], p[1] - from[1]) > 1e-9) out.path.push_back(p);
    }
    return out;
}

std::vector<std::string> macro_lines(const std::string &text) {
    std::vector<std::string> out;
    for (size_t from = 0; from <= text.size();) {
        const size_t end = std::min(text.find('\n', from), text.size());
        std::string line = text.substr(from, end - from);
        from = end + 1;
        line = trimmed(line.substr(0, line.find(';')));
        if (line.empty()) continue;
        for (char &c : line)
            if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (length(line) > 78) throw ValueError("A macro line has at most 78 characters");
        const auto letter = [](char c) { return c >= 'A' && c <= 'Z'; };
        for (const char c : line)
            if (!letter(c) && !(c >= '0' && c <= '9') && c != ' ' && c != '.' && c != '+' && c != '-')
                throw ValueError("A macro holds plain G-code words only: letters, numbers, spaces and . + -");
        if (!letter(line[0])) throw ValueError("A macro line starts with a G-code word, such as G0 or M5");
        out.push_back(line);
    }
    if (out.empty()) throw ValueError("The macro has no G-code in it");
    if (out.size() > 100) throw ValueError("A macro has 1 to 100 lines");
    return out;
}

Json macro(const Json &raw) {
    if (!raw.is_object()) throw ValueError("A macro must be an object");
    const std::string name = trimmed(text_of(raw, "name"));
    bool sound = !name.empty() && length(name) <= 60;
    for (const char c : name) sound = sound && static_cast<unsigned char>(c) >= 0x20;
    if (!sound) throw ValueError("Give the macro a name of 1 to 60 characters");
    const Json *text = find(raw, "text");
    if (!text || !text->is_string() || length(text->get<std::string>()) > 8000) throw ValueError("A macro is text, one G-code line to a row");
    macro_lines(text->get<std::string>());
    return Json{{"name", name}, {"text", *text}};
}

Json macro_library(const Json &raw) {
    const Json *list = find(raw, "macros");
    if (text_of(raw, "format") != kMacros || !list || !list->is_array()) throw ValueError("This is not a KerfKite macro library");
    if (list->size() > 100) throw ValueError("A macro library holds at most 100 macros");
    Json macros = Json::array();
    std::set<std::string> names;
    for (const Json &each : *list) {
        macros.push_back(macro(each));
        std::string name = text_of(macros.at(macros.size() - 1), "name");
        for (char &c : name)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (!names.insert(name).second) throw ValueError("Two macros in the library have the same name");
    }
    return Json{{"format", kMacros}, {"macros", macros}};
}

Json starter_macros() {
    return Json::parse(R"({"format":"kerfkite-macros/1","macros":[
        {"name":"Go to work zero, raised","text":"G90\nG0 Z5 ; lift first\nG0 X0 Y0"},
        {"name":"Spindle and coolant off","text":"M5\nM9"},
        {"name":"Raise Z 20 mm","text":"G91\nG0 Z20\nG90"},
        {"name":"Dwell 2 seconds","text":"G4 P2"}]})");
}

}  // namespace machine
}  // namespace desktop
}  // namespace kerfkite
