#include "profiles.hpp"

#include <algorithm>
#include <iterator>

#include "words.hpp"

namespace kerfkite {
namespace desktop {
namespace machine {

Json profile(const Json &raw) {
    const std::string name = trimmed(text_of(raw, "name"));
    if (name.empty() || length(name) > 80) throw ValueError("Enter a machine name of 1\xe2\x80\x93" "80 characters.");
    const auto within = [&](const char *key, double low, double high) {
        const Json *value = find(raw, key);
        return value && value->is_number() && std::isfinite(value->get<double>()) && value->get<double>() >= low && value->get<double>() <= high;
    };
    if (!within("width", 1, 2000) || !within("height", 1, 2000)) throw ValueError("Enter X and Y travel between 1 and 2,000 mm.");
    const Json *z = find(raw, "zTravel");
    if (!(z && z->is_null()) && !within("zTravel", .1, 2000)) throw ValueError("Enter measured Z travel in mm or leave it blank.");
    const std::string protocol = text_of(raw, "protocol");
    static const char *known[] = {"grbl", "xpro-v5", "marlin", "fluidnc", "grblhal", "linuxcnc", "mach3", "mach4", "uccnc"};
    if (std::find(std::begin(known), std::end(known), protocol) == std::end(known)) throw ValueError("Unsupported controller protocol");
    Json out{{"name", name}, {"width", raw.at("width")}, {"height", raw.at("height")}, {"zTravel", *z}, {"protocol", protocol}};
    // A profile made from a controller's own report remembers which machine it describes.
    const std::string source = text_of(raw, "source");
    if (!source.empty() && length(source) <= 120) out["source"] = source;
    return out;
}

bool own_id(const std::string &id) {
    return id.size() == 41 && id.compare(0, 5, "user-") == 0 && id.find_first_not_of("0123456789abcdef-", 5) == std::string::npos;
}

Fitted fitted(const Json &environment, const Json &settings) {
    Fitted out;
    const struct {
        const char *setting, *label, *limit;
    } limits[] = {{"power", "Speed or power", "power_max"}, {"feed", "Feed", "feed_max"}, {"plunge", "Plunge feed", "plunge_max"}};
    for (const auto &each : limits) {
        const Json *limit = find(environment, each.limit), *now = find(settings, each.setting);
        if (!limit || !limit->is_number() || limit->get<double>() == 0 || !now || !now->is_number() || now->get<double>() <= limit->get<double>()) continue;
        // Never above the limit, as rounding to the nearest thousandth could be.
        const Json value = plain(std::floor(limit->get<double>() * 1000 + 1e-6) / 1000);
        out.settings[each.setting] = value;
        out.done.push_back(std::string(each.label) + " lowered to the controller limit of " + value.dump());
    }
    const Json *laser = find(environment, "laser_mode");
    if (laser && laser->is_boolean() && laser->get<bool>() != (text_of(settings, "mode") == "laser")) {
        const char *head = laser->get<bool>() ? "laser" : "router";
        out.settings["mode"] = head;
        out.done.push_back(std::string("Head set to ") + head + " to match the controller");
    }
    return out;
}

std::string report_words(const Json &description, const std::vector<std::string> &done) {
    const auto joined = [](const std::vector<std::string> &rows, const char *between) {
        std::string out;
        for (const std::string &row : rows) out += (out.empty() ? "" : between) + row;
        return out;
    };
    const auto rows = [&](const char *name) {
        std::vector<std::string> out;
        if (const Json *list = find(description, name))
            if (list->is_array())
                for (const Json &row : *list) out.push_back(row.get<std::string>());
        return out;
    };
    std::string out = done.empty() ? "The controller reported no workspace size." : joined(done, ". ") + ".";
    const std::vector<std::string> said = rows("reported"), missing = rows("missing");
    if (!said.empty()) out += " Reported: " + joined(said, ", ") + ".";
    if (!missing.empty()) out += " Not reported, set by hand: " + joined(missing, ", ") + ".";
    for (const std::string &warning : rows("warnings")) out += " " + warning + ".";
    return out;
}

std::vector<Reported> reported(const Json &status, const Json &report) {
    std::vector<Reported> out;
    if (const Json *settings = find(status, "settings")) {
        const auto value = [&](const std::string &key) { return find(*settings, key.c_str()); };
        const auto amount = [&](int number, const std::string &meaning, const char *unit) {
            const Json *found = value(std::to_string(number));
            if (found && found->is_number()) out.push_back({"$" + std::to_string(number), meaning, words(found->get<double>()) + unit});
        };
        const auto choice = [&](int number, const char *meaning, const char *on, const char *off) {
            const Json *found = value(std::to_string(number));
            if (found && found->is_number()) out.push_back({"$" + std::to_string(number), meaning, found->get<double>() != 0 ? on : off});
        };
        const std::string axes[] = {"X", "Y", "Z"};
        for (int k = 0; k < 3; ++k) amount(130 + k, axes[k] + " travel", " mm");
        for (int k = 0; k < 3; ++k) amount(110 + k, axes[k] + " fastest feed", " mm/min");
        for (int k = 0; k < 3; ++k) amount(100 + k, axes[k] + " steps for a millimetre", "");
        choice(22, "Homing", "On: the machine finds its own corner with Home", "Off: there is no Home; set work zero by hand each time");
        choice(20, "Soft limits", "On: the controller refuses moves beyond its travel", "Off: the controller does not guard its travel");
        choice(21, "Limit switches stop the machine", "Yes", "No");
        choice(32, "Laser mode", "On: for a laser", "Off: for a router or spindle");
        amount(30, "Spindle maximum (or laser power maximum)", "");
    }
    const Json *settings = find(report, "settings");
    const struct {
        const char *code, *meaning, *unit;
    } rows[] = {{"M92", " steps for a millimetre", ""}, {"M203", " fastest feed", " mm/s"}, {"M201", " fastest acceleration", " mm/s\xc2\xb2"}};
    for (const auto &row : rows)
        for (const char *axis : {"X", "Y", "Z"}) {
            const Json *code = settings ? find(*settings, row.code) : nullptr, *found = code ? find(*code, axis) : nullptr;
            if (found && found->is_number()) out.push_back({std::string(row.code) + " " + axis, axis + std::string(row.meaning), words(found->get<double>()) + row.unit});
        }
    return out;
}

}  // namespace machine
}  // namespace desktop
}  // namespace kerfkite
