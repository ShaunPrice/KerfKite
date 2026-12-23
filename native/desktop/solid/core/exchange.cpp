#include "exchange.hpp"

#include <cmath>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

namespace {

bool valid_net(const Json &patch) {
    const Json *rows = member(patch, "poles");
    if (!rows || !rows->is_array() || rows->size() < 2 || rows->size() > 8) return false;
    for (const Json &row : *rows) {
        if (!row.is_array() || row.size() < 2 || row.size() > 8 || row.size() != rows->at(0).size()) return false;
        for (const Json &p : row) {
            if (!p.is_array() || p.size() != 3) return false;
            for (const Json &v : p)
                if (!v.is_number() || !(std::fabs(v.get<double>()) <= 100000)) return false;
        }
    }
    return true;
}

bool is_sheet(const Json &surface) { return member(surface, "kind") && surface.at("kind") == Json("sheet"); }

bool valid_surface(const Json &surface) {
    if (!is_sheet(surface)) return valid_net(surface);
    const Json *axis = member(surface, "axis"), *patches = member(surface, "patches");
    if (!axis || (*axis != Json("u") && *axis != Json("v")) || !patches || !patches->is_array() || patches->size() < 2 || patches->size() > 16) return false;
    for (const Json &patch : *patches)
        if (!valid_net(patch)) return false;
    return true;
}

Json &patch_in(Json &surface, size_t patch) { return member(surface, "patches") ? surface["patches"].at(patch) : surface; }

Json ones(size_t rows, size_t columns) {
    Json out = Json::array();
    for (size_t i = 0; i < rows; ++i) {
        Json row = Json::array();
        for (size_t j = 0; j < columns; ++j) row.push_back(1);
        out.push_back(std::move(row));
    }
    return out;
}

double at(const Json &p, size_t i) { return p.at(i).get<double>(); }

// b and as far again as it is from a.
Json beyond(const Json &a, const Json &b) {
    Json out = Json::array();
    for (size_t k = 0; k < 3; ++k) out.push_back(number(2 * at(b, k) - at(a, k)));
    return out;
}

Json without_last(const Json &list) {
    Json out = Json::array();
    for (size_t i = 0; i + 1 < list.size(); ++i) out.push_back(list.at(i));
    return out;
}

}  // namespace

Json saddle(bool flat) {
    Json poles = Json::array();
    for (int i = 0; i < 4; ++i) {
        Json row = Json::array();
        for (int j = 0; j < 4; ++j) row.push_back(Json::array({20 * i, 12 * j, flat ? Json(0) : number(3 * (i - 1.5) * (j - 1.5))}));
        poles.push_back(std::move(row));
    }
    Json out = Json::object();
    out["poles"] = std::move(poles);
    return out;
}

bool valid_exchange(const Json &saved) {
    const Json *version = member(saved, "version"), *surface = member(saved, "surface"), *reference = member(saved, "reference");
    if (!version || *version != Json(1) || !surface || !valid_surface(*surface)) return false;
    if (!reference) return true;
    const Json *content = member(*reference, "content"), *name = member(*reference, "name");
    return content && content->is_string() && name && name->is_string();
}

Json read_exchange(const Json *saved) {
    if (saved && !saved->is_null()) {
        if (!valid_exchange(*saved)) throw ValueError("Unsupported exchange document. Open a supported project to edit surfaces and STEP files.");
        return *saved;
    }
    Json out = Json::object();
    out["version"] = 1;
    out["surface"] = saddle(false);
    out["reference"] = Json();
    return out;
}

const Json &patch_of(const Json &surface, size_t patch) {
    const Json *patches = member(surface, "patches");
    return patches ? patches->at(patch) : surface;
}

size_t patches_of(const Json &surface) {
    const Json *patches = member(surface, "patches");
    return patches ? patches->size() : 1;
}

bool follows(const Json &surface, size_t patch, size_t row, size_t column) {
    if (patch == 0) return false;
    const size_t along = member(surface, "axis") && surface.at("axis") == Json("u") ? row : column;
    const Json *continuity = member(patch_of(surface, patch), "continuity");
    return along == 0 || (along == 1 && continuity && *continuity == Json("tangent"));
}

Json with_pole(const Json &surface, const PoleEdit &edit) {
    for (const double v : edit.at)
        if (!(std::fabs(v) <= 100000)) throw ValueError("Enter three finite coordinates within \xc2\xb1" "100000 mm.");
    if (!(edit.weight >= 0.001 && edit.weight <= 1000)) throw ValueError("Point weight must be from 0.001 to 1000.");
    Json out = surface;
    Json &patch = patch_in(out, edit.patch);
    patch["poles"].at(edit.row).at(edit.column) = Json::array({number(edit.at[0]), number(edit.at[1]), number(edit.at[2])});
    patch["kind"] = edit.basis;
    if (edit.basis == "bspline") patch["degrees"] = Json::array({edit.degrees[0], edit.degrees[1]});
    if (!member(patch, "weights")) patch["weights"] = ones(patch.at("poles").size(), patch.at("poles").at(0).size());
    patch["weights"].at(edit.row).at(edit.column) = number(edit.weight);
    return out;
}

Json extended(const Json &surface, size_t patch, bool along_u) {
    Json out = surface;
    Json &net = patch_in(out, patch), &poles = net["poles"];
    const bool weighted = member(net, "weights") != nullptr;
    const size_t rows = poles.size(), columns = poles.at(0).size();
    if ((along_u ? rows : columns) >= 8) return Json();
    if (along_u) {
        Json row = Json::array();
        for (size_t j = 0; j < columns; ++j) row.push_back(beyond(poles.at(rows - 2).at(j), poles.at(rows - 1).at(j)));
        poles.push_back(std::move(row));
        if (weighted) net["weights"].push_back(Json(net.at("weights").at(rows - 1)));
        return out;
    }
    for (size_t i = 0; i < rows; ++i) {
        Json &row = poles.at(i);
        row.push_back(beyond(row.at(columns - 2), row.at(columns - 1)));
        if (weighted) net["weights"].at(i).push_back(Json(net.at("weights").at(i).at(columns - 1)));
    }
    return out;
}

Json joined(const Json &surface, const std::string &wanted) {
    Json original = surface, sheet;
    const std::string axis = member(surface, "axis") ? surface.at("axis").get<std::string>() : wanted;
    if (is_sheet(original)) {
        sheet = original;
    } else {
        sheet = Json::object();
        sheet["kind"] = "sheet";
        sheet["axis"] = axis;
        sheet["trim"] = member(original, "trim") ? original.at("trim") : Json::array({0, 1, 0, 1});
        original.erase("trim");
        if (member(original, "boundary")) {
            sheet["boundary"] = original.at("boundary");
            original.erase("boundary");
        }
        sheet["patches"] = Json::array();
        sheet["patches"].push_back(original);
    }
    if (sheet.at("patches").size() >= 16) throw ValueError("A surface may contain up to 16 patches.");
    const Json previous = sheet.at("patches").at(sheet.at("patches").size() - 1);
    const Json &poles = previous.at("poles"), *weights = member(previous, "weights");
    const size_t rows = poles.size(), columns = poles.at(0).size();
    const bool u = axis == "u";
    Json patch = previous;
    patch["continuity"] = "position";
    patch["weights"] = ones(rows, columns);
    for (size_t i = 0; i < rows; ++i)
        for (size_t j = 0; j < columns; ++j) {
            const Json &edge = u ? poles.at(rows - 1).at(j) : poles.at(i).at(columns - 1), &inside = u ? poles.at(rows - 2).at(j) : poles.at(i).at(columns - 2);
            Json pole = Json::array();
            for (size_t k = 0; k < 3; ++k) pole.push_back(number(at(edge, k) + static_cast<double>(u ? i : j) * (at(edge, k) - at(inside, k))));
            patch["poles"].at(i).at(j) = std::move(pole);
            if (weights) patch["weights"].at(i).at(j) = u ? weights->at(rows - 1).at(j) : weights->at(i).at(columns - 1);
        }
    sheet["patches"].push_back(std::move(patch));
    return sheet;
}

Json without_last_patch(const Json &surface) {
    if (!member(surface, "patches")) return surface;
    Json sheet = surface;
    sheet["patches"] = without_last(surface.at("patches"));
    if (sheet.at("patches").size() > 1) return sheet;
    Json out = sheet.at("patches").at(0);
    out["trim"] = member(sheet, "trim") ? sheet.at("trim") : Json::array({0, 1, 0, 1});
    if (member(sheet, "boundary")) out["boundary"] = sheet.at("boundary");
    return out;
}

Json with_continuity(const Json &surface, size_t patch, const std::string &continuity) {
    Json out = surface;
    patch_in(out, patch)["continuity"] = continuity;
    return out;
}

Json with_trim(const Json &surface, const Json &trim) {
    Json out = surface;
    if (trim.is_null()) out.erase("trim");
    else out["trim"] = trim;
    return out;
}

Json with_boundary(const Json &surface, const Json &rings) {
    Json out = surface;
    if (rings.is_null()) out.erase("boundary");
    else out["boundary"] = rings;
    return out;
}

Json read_loop(const std::string &text) {
    const char *refusal = "Enter up to 64 pairs of numbers between 0 and 1.";
    Json out = Json::array();
    const std::string all = trimmed(text);
    for (size_t from = 0; from < all.size();) {
        size_t end = all.find('\n', from);
        if (end == std::string::npos) end = all.size();
        const std::string line = trimmed(all.substr(from, end - from));
        from = end + 1;
        const size_t gap = line.find_first_of(", \t"), next = gap == std::string::npos ? gap : line.find_first_not_of(", \t", gap);
        if (next == std::string::npos) throw ValueError(refusal);
        const double u = plain(Json(line.substr(0, gap))), v = plain(Json(line.substr(next)));
        if (!(u >= 0 && u <= 1 && v >= 0 && v <= 1) || out.size() >= 64) throw ValueError(refusal);
        out.push_back(point(P2{u, v}));
    }
    return out;
}

std::string loop_text(const Json &ring) {
    std::string out;
    for (const Json &p : ring) out += (out.empty() ? "" : "\n") + value_text(p.at(0)) + ", " + value_text(p.at(1));
    return out;
}

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite
