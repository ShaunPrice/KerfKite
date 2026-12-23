#include "quote.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "kerfkite/errors.hpp"
#include "values.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

Cycle cycle_time(const Json &lines, const std::array<double, 3> &rapid, const std::array<double, 3> &start, const std::string &protocol,
                 const std::string &dwell_units) {
    if (std::any_of(rapid.begin(), rapid.end(), [](double v) { return !(v > 0 && v <= 100000); }) ||
        std::any_of(start.begin(), start.end(), [](double v) { return !(std::fabs(v) <= 10000); }))
        throw ValueError("Enter three valid axis rapid rates and a starting position.");
    const bool configured = protocol == "mach3" || protocol == "uccnc";
    if (configured && dwell_units != "seconds" && dwell_units != "milliseconds") throw ValueError("Select the dwell units configured on this controller.");
    const bool milliseconds = protocol == "marlin" || (configured && dwell_units == "milliseconds");
    static const std::vector<std::string> still = {"G17", "G94", "G54", "G40", "G49", "G80", "G61", "M3", "M4", "M5", "M30"};
    const std::string letters = "XYZFPS";
    bool metric = false, absolute = false;
    double feed = 0;
    std::array<double, 3> at = start;
    Cycle out;
    for (size_t number = 0; number < lines.size(); ++number) {
        const std::string &line = lines.at(number).get_ref<const std::string &>(), place = " on line " + std::to_string(number + 1);
        std::vector<std::string> parts;
        for (size_t i = 0; i < line.size();) {
            const size_t first = line.find_first_not_of(" \t\r\n\f\v", i), last = std::min(line.find_first_of(" \t\r\n\f\v", first), line.size());
            if (first == std::string::npos) break;
            parts.push_back(line.substr(first, last - first));
            i = last;
        }
        if (parts.empty()) continue;
        const std::string &command = parts[0];
        if (command == "G21") metric = true;
        if (command == "G90") absolute = true;
        if (command == "G21" || command == "G90" || std::find(still.begin(), still.end(), command) != still.end()) continue;
        if (command != "G0" && command != "G1" && command != "G4") throw ValueError("Cycle estimate cannot interpret " + command + place);
        std::array<double, 6> values;
        values.fill(std::nan(""));
        for (size_t i = 1; i < parts.size(); ++i) {
            const std::string &word = parts[i];
            const size_t letter = letters.find(word[0]);
            const double value = word.size() > 1 && word.find_first_not_of("-.0123456789", 1) == std::string::npos ? number_from(word.substr(1)) : std::nan("");
            if (letter == std::string::npos || std::isnan(value) || !std::isnan(values[letter])) throw ValueError("Invalid program word" + place);
            values[letter] = value;
        }
        if (command == "G4") {
            if (!(values[4] >= 0)) throw ValueError("Invalid dwell" + place);
            out.dwell += values[4] / (milliseconds ? 60000 : 60);
            continue;
        }
        if (!metric || !absolute) throw ValueError("Cycle time requires absolute millimetre coordinates.");
        std::array<double, 3> by{};
        for (size_t k = 0; k < 3; ++k) by[k] = (std::isnan(values[k]) ? at[k] : values[k]) - at[k];
        if (!std::isnan(values[3])) feed = values[3];
        if (command == "G0") {
            double longest = 0;
            for (size_t k = 0; k < 3; ++k) longest = std::max(longest, std::fabs(by[k]) / rapid[k]);
            out.travel += longest;
        } else {
            if (feed <= 0) throw ValueError("Missing feed rate" + place);
            out.cut += std::sqrt(by[0] * by[0] + by[1] * by[1] + by[2] * by[2]) / feed;
        }
        for (size_t k = 0; k < 3; ++k) at[k] += by[k];
    }
    return out;
}

double cycle_factor(const Cycle &cycle, double measured) {
    const double motion = cycle.cut + cycle.travel;
    if (!std::isfinite(measured) || measured <= cycle.dwell || motion <= 0)
        throw ValueError("Enter the measured cycle duration, including dwell, for this preview.");
    return (measured - cycle.dwell) / motion;
}

const std::vector<CostField> COST_FIELDS = {
    {"quantity", "Quantity", 1},
    {"material", "Material / unit", 0},
    {"waste", "Material waste \xc2\xb7 %", 0},
    {"minutes", "Cutting time / unit \xc2\xb7 min", 0},
    {"timeFactor", "Cut-time multiplier", 1.25},
    {"extraMinutes", "Travel / startup per unit \xc2\xb7 min", 0},
    {"machineRate", "Machine cost / hour", 0},
    {"setupMinutes", "Setup labour / order \xc2\xb7 min", 0},
    {"finishMinutes", "Finishing / unit \xc2\xb7 min", 0},
    {"laborRate", "Labour cost / hour", 0},
    {"tooling", "Tooling / consumables per unit", 0},
    {"other", "Other costs / order", 0},
    {"margin", "Gross margin \xc2\xb7 %", 0},
    {"tax", "Tax \xc2\xb7 % (set for your quote)", 0},
};

Json estimate(const Json &input) {
    const auto n = [&input](const char *name, double low = 0, double high = 1e9) {
        const double value = number_from(member(input, name));
        if (!(value >= low && value <= high)) throw ValueError(std::string("Invalid ") + name);
        return value;
    };
    const double quantity = n("quantity", 1, 100000);
    if (quantity != std::floor(quantity)) throw ValueError("Quantity must be a whole number");
    const double each = n("material"), waste = n("waste", 0, 100), material = each * (1 + waste / 100) * quantity;
    const double cutting = n("minutes"), factor = n("timeFactor", 1, 20), extra = n("extraMinutes"), minutes = cutting * factor + extra;
    const double machine = minutes / 60 * n("machineRate") * quantity;
    const double setup = n("setupMinutes"), finish = n("finishMinutes"), labor = (setup + finish * quantity) / 60 * n("laborRate");
    const double tooling = n("tooling") * quantity, other = n("other"), cost = material + machine + labor + tooling + other;
    const double margin = n("margin", 0, 95), subtotal = cost / (1 - margin / 100), tax = subtotal * n("tax", 0, 100) / 100;
    if (!std::isfinite(subtotal + tax) || subtotal + tax > 1e12) throw ValueError("Estimate exceeds supported total");
    const auto money = [](double x) { return round_half_up((x + std::numeric_limits<double>::epsilon()) * 100) / 100; };
    Json out = Json::object();
    out["quantity"] = quantity;
    out["material"] = money(material);
    out["machine"] = money(machine);
    out["labor"] = money(labor);
    out["tooling"] = money(tooling);
    out["other"] = money(other);
    out["cost"] = money(cost);
    out["subtotal"] = money(subtotal);
    out["tax"] = money(tax);
    out["total"] = money(money(subtotal) + money(tax));
    out["unitExTax"] = money(subtotal / quantity);
    out["estimatedMachineMinutes"] = minutes * quantity;
    out["marginPercent"] = margin;
    return out;
}

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
