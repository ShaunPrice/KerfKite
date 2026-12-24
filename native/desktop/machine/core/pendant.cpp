#include "pendant.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <regex>

#include "../../artwork/core/qr.hpp"
#include "words.hpp"

namespace kerfkite {
namespace desktop {
namespace machine {

Json jog_of_key(const std::string &key) {
    static const struct {
        const char *key, *axis;
        int direction;
    } keys[] = {{"ArrowLeft", "X", -1}, {"ArrowRight", "X", 1}, {"ArrowDown", "Y", -1}, {"ArrowUp", "Y", 1}, {"PageDown", "Z", -1}, {"PageUp", "Z", 1}};
    for (const auto &each : keys)
        if (key == each.key) return Json::array({Json(each.axis), Json(each.direction)});
    return Json();
}

Json jog_command(const Json &intent, double step, double feed) {
    static const double steps[] = {.01, .1, 1, 10};
    const std::string axis = intent.is_array() && intent.size() == 2 && intent.at(0).is_string() ? intent.at(0).get<std::string>() : std::string();
    const double direction = intent.is_array() && intent.size() == 2 && intent.at(1).is_number() ? intent.at(1).get<double>() : 0;
    if ((axis != "X" && axis != "Y" && axis != "Z") || std::fabs(direction) != 1 || std::find(std::begin(steps), std::end(steps), step) == std::end(steps) ||
        !(feed >= 1 && feed <= 1000))
        throw ValueError("Choose a valid axis, step and feed (1\xe2\x80\x93" "1000 mm/min)");
    return Json{{"action", "jog"}, {"axis", axis}, {"distance", plain(direction * step)}, {"feed", plain(feed)}};
}

Json jog_of_pad(const PadState &pad, const std::string &mapping, int hold_button) {
    if ((mapping != "xy" && mapping != "xyz") || (hold_button != 0 && hold_button != 4 && hold_button != 5) || !pad.buttons[static_cast<size_t>(hold_button)]) return Json();
    static const struct {
        size_t index;
        const char *axis;
        int sign;
    } axes[] = {{0, "X", 1}, {1, "Y", -1}, {3, "Z", -1}};
    Json best;
    double most = .6;
    for (const auto &each : axes) {
        const double value = pad.axes[each.index];
        if ((each.index == 3 && mapping != "xyz") || !std::isfinite(value) || std::fabs(value) <= most) continue;
        best = Json::array({Json(each.axis), Json(value > 0 ? each.sign : -each.sign)});
        most = std::fabs(value);
    }
    return best;
}

void PadRules::start() { *this = PadRules(); }

PadRules::Asked PadRules::look(double now, const PadState &pad, const std::string &mapping, int hold_button, double step, double feed, bool free) {
    const bool stop = pad.buttons[kPadStop], hold = pad.buttons[kPadHold];
    if (stop && !stop_down_) return stop_down_ = true, Asked{Ask::Stop, Json(), 0};
    if (hold && !hold_down_) return hold_down_ = true, Asked{Ask::Hold, Json(), 0};
    stop_down_ = stop_down_ && stop;
    hold_down_ = hold_down_ && hold;
    if (stop || hold || !free || now < next_) return {};
    if (hold_button < 0 || static_cast<size_t>(hold_button) >= pad.buttons.size() || !pad.buttons[static_cast<size_t>(hold_button)]) return let_go_ = false, Asked{};
    if (let_go_) return {};
    const Json intent = jog_of_pad(pad, mapping, hold_button);
    if (intent.is_null()) return centre_ = false, Asked{};
    if (centre_) return {};
    centre_ = true;
    step = std::min(1.0, step);
    next_ = now + std::max(250.0, step / feed * 60000 + 150);
    return {Ask::Jog, intent, step};
}

std::string pairing_link(const Json &pairing, const std::string &address) {
    const Json *enabled = find(pairing, "enabled"), *port = find(pairing, "port");
    std::string host = trimmed(address);
    if (!enabled || *enabled != Json(true) || !port || !port->is_number() || host.empty()) return std::string();
    for (char &c : host)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    static const std::regex v6(R"(\[?([0-9a-f:.]*:[0-9a-f:.]*:[0-9a-f:.]*)\]?)"), name(R"([a-z0-9_-]+(\.[a-z0-9_-]+)*\.?)"), numbers(R"((.*\.)?[0-9]+\.?)"),
        v4(R"((\d{1,2}|1\d\d|2[0-4]\d|25[0-5])(\.(\d{1,2}|1\d\d|2[0-4]\d|25[0-5])){3})");
    std::smatch found;
    if (std::regex_match(host, found, v6)) {
        host = "[" + found[1].str() + "]";
    } else if (!std::regex_match(host, name) || (std::regex_match(host, numbers) && !std::regex_match(host, v4))) {
        return std::string();
    }
    const std::string scheme = text_of(pairing, "scheme"), fragment = text_of(pairing, "fragment");
    const std::string at = std::to_string(port->get<long long>());
    const bool usual = (scheme == "http" && at == "80") || (scheme == "https" && at == "443");
    return scheme + "://" + host + (usual ? "" : ":" + at) + "/#" + (fragment.empty() ? "token=" + text_of(pairing, "token") : fragment);
}

std::vector<std::vector<bool>> pairing_code(const std::string &link) {
    static const std::regex pairing(R"(https?://[^\s#]+/#token=[^\s]+)");
    if (link.size() > 400 || !std::regex_match(link, pairing)) throw ValueError("Not a pairing link.");
    return qr_code(link);
}

}  // namespace machine
}  // namespace desktop
}  // namespace kerfkite
