#include "pendant.hpp"

#include <algorithm>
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
