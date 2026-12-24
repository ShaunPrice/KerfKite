#include "machine_view.hpp"

#include <cctype>
#include <cstdio>

namespace kerfkite {
namespace desktop {

namespace {

bool flag(const Json &status, const char *name) {
    const auto found = status.find(name);
    return found != status.end() && found->is_boolean() && found->get<bool>();
}

std::string words(const Json &status, const char *name) {
    const auto found = status.find(name);
    return found != status.end() && found->is_string() ? found->get<std::string>() : std::string();
}

std::string coordinates(const Json &status, const char *name) {
    const auto found = status.find(name);
    std::string out;
    if (found == status.end() || !found->is_object()) return out;
    for (const char *axis : {"x", "y", "z", "a", "b", "c"}) {
        const auto value = found->find(axis);
        if (value == found->end() || !value->is_number()) continue;
        char text[48];
        std::snprintf(text, sizeof text, "%s%c %.3f", out.empty() ? "" : "  ", std::toupper(static_cast<unsigned char>(axis[0])), value->get<double>());
        out += text;
    }
    return out;
}

// Connected, but not yet told what the controller is set to: until then the driver refuses everything but a stop.
bool asking(const Json &status) {
    const auto found = status.find("ready");
    return flag(status, "connected") && !flag(status, "active") && words(status, "error").empty() && words(status, "state") == "Idle" && found != status.end() && found->is_boolean() &&
           !found->get<bool>();
}

// The axes "Set work zero" is for, as the driver names them: a rotary axis is among them when its zero has moved.
std::string zero_letters(const Json &status) {
    const std::string given = words(status, "zero_axes");
    return given.size() < 3 ? std::string("XYZ") : given;
}
bool rotary_zero(const Json &status) { return zero_letters(status).size() > 3; }
std::string zero_axes(const Json &status) {
    const std::string letters = zero_letters(status);
    std::string out;
    for (size_t k = 0; k < letters.size(); ++k) out += (k == 0 ? "" : k + 1 == letters.size() ? " and " : ", ") + std::string(1, letters[k]);
    return out;
}

}  // namespace

std::string zero_question(const Json &status) {
    return "Set work zero to where the tool is now, on " + zero_axes(status) + "?" + (rotary_zero(status) ? " The rotary axis has to be at its start angle." : "");
}

std::string position_text(const Json &status) {
    const std::string work = coordinates(status, "work_position"), reported = coordinates(status, "position");
    if (!work.empty()) return "Work  " + work;
    if (reported.empty()) return "Position unavailable";
    return (words(status.at("position"), "basis") == "WPos" ? "Work  " : "Machine  ") + reported;
}

Notice notice_of(const Json &status) {
    const std::string error = words(status, "error"), state = words(status, "state");
    if (!flag(status, "connected")) return {error, !error.empty()};
    if (!error.empty()) {
        if (error.find("Unlock") != std::string::npos || error.find("reconnect") != std::string::npos) return {error, true};
        const char *next = flag(status, "simulated") ? "Use Stop to go on."
                           : flag(status, "recoverable") ? "Check the machine, then use Home, or Unlock and set work zero."
                           : words(status, "protocol") == "marlin" ? "Reset the controller, then disconnect and connect again."
                                                                   : "Waiting for the controller. If this stays, disconnect and connect again.";
        return {error + ". " + next, true};
    }
    if (asking(status)) return {"Reading the controller's settings. If this stays, disconnect and connect again.", false};
    if (state == "Alarm")
        return {"The controller is locked, as many are after they start. Use Home. If the machine has no homing switches, check that it is safe, "
                "use Unlock and set work zero.",
                false};
    if (state == "Door open") return {"The safety door is open and the job is held. Close it, then use Resume.", false};
    if (flag(status, "position_lost") && !flag(status, "active"))
        return {std::string(words(status, "protocol") == "marlin"
                                ? "Work zero is not set: Marlin forgets it when it restarts and when it homes, and it moves with a changed M92. Set it again before "
                                  "you run a job, after homing."
                                : "Work zero is not set: the controller has restarted, was stopped while moving, or had a setting changed that moves it (an axis's "
                                  "steps, direction or homing). Set it again before you run a job. Homing does instead on a machine that keeps its zero, but not after "
                                  "a changed setting.") +
                    (rotary_zero(status) ? " Turn the rotary axis to its start angle first: work zero is set on " + zero_axes(status) + " together." : ""),
                false};
    return {};
}

Allowed allowed(const Json &status) {
    Allowed can;
    if (!flag(status, "connected")) return can;
    const std::string state = words(status, "state");
    const bool active = flag(status, "active"), faulted = !words(status, "error").empty();
    const bool idle = !active && state == "Idle" && !faulted && !asking(status), recover = !active && flag(status, "recoverable");
    can.home = idle || recover;
    can.unlock = recover || (idle && flag(status, "simulated"));
    can.zero = can.jog = idle;
    can.run = idle && !flag(status, "position_lost");
    // Something has to be moving: a job, or a jog or homing the controller reports.
    can.hold = !faulted && (active || (state != "Idle" && state != "Alarm")) && state != "Hold requested" && state != "Decelerating" && state != "Hold" && state != "Door open";
    can.resume = !faulted && state == "Hold";
    can.reset = true;
    return can;
}

}  // namespace desktop
}  // namespace kerfkite
