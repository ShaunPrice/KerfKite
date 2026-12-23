#include "templates.hpp"

#include <algorithm>
#include <cmath>
#include <set>

#include "../../../core/src/inflate.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

namespace {

constexpr size_t kMostTemplates = 200, kMostPaths = 3000, kMostPoints = 100000;
const char kFormat[] = "pi-cnc-templates/1";

[[noreturn]] void broken() { throw ValueError("The template catalogue is damaged. Install KerfKite again."); }

size_t length_at(const std::string &file, size_t at) {
    if (at + 4 > file.size()) broken();
    size_t out = 0;
    for (size_t i = 4; i-- > 0;) out = out << 8 | static_cast<unsigned char>(file[at + i]);
    return out;
}

const Json *member(const Json &object, const char *name) {
    if (!object.is_object()) return nullptr;
    const auto found = object.find(name);
    return found == object.end() ? nullptr : &*found;
}

std::string unpacked(const std::string &file, size_t from, size_t size, size_t length) {
    if (from > file.size() || size > file.size() - from) broken();
    std::vector<unsigned char> out;
    if (detail::zlib_decompress(reinterpret_cast<const unsigned char *>(file.data()) + from, size, length, out) != detail::Inflated::Ok) broken();
    return std::string(out.begin(), out.end());
}

}  // namespace

Catalogue::Catalogue(std::string file) : file_(std::move(file)) {
    const std::string mark = "KKTMPL1\n";
    if (file_.compare(0, mark.size(), mark) != 0) broken();
    const size_t length = length_at(file_, mark.size());
    size_t from = mark.size() + 4 + length;
    if (from > file_.size()) broken();
    const Json list = Json::parse(unpacked(file_, mark.size() + 4, length, 4000000), nullptr, false);
    if (!list.is_array() || list.size() != 2) broken();
    for (const Json &group : list.at(0)) {
        groups_.push_back({from, group.at(0).get<size_t>(), group.at(1).get<size_t>(), {}});
        from += groups_.back().size;
    }
    if (from != file_.size()) broken();
    for (const Json &row : list.at(1)) {
        const size_t group = row.at(0).get<size_t>();
        groups_.at(group).members.push_back(templates_.size());
        templates_.push_back({row.at(1).get<std::string>(), row.at(2).get<std::string>(), row.at(3).get<std::string>(), row.at(4).get<double>(), group,
                              groups_[group].members.size() - 1});
    }
}

const Outlines &Catalogue::paths(const Template &which) const {
    const auto found = unpacked_.find(which.group);
    if (found != unpacked_.end()) return found->second.at(which.place);
    const Group &group = groups_.at(which.group);
    const std::string bytes = unpacked(file_, group.from, group.size, group.length);
    size_t at = 0;
    const auto next = [&] {
        size_t value = 0;
        for (int shift = 0; shift < 42; shift += 7) {
            if (at >= bytes.size()) broken();
            const unsigned char byte = static_cast<unsigned char>(bytes[at++]);
            value |= static_cast<size_t>(byte & 0x7f) << shift;
            if (byte < 0x80) return value;
        }
        broken();
    };
    std::vector<Outlines> all(group.members.size());
    size_t points = 0;
    for (Outlines &paths : all) {
        paths.resize(next());
        for (Outline &path : paths) {
            path.resize(next());
            points += path.size();
            if (points > bytes.size()) broken();
        }
    }
    for (size_t axis = 0; axis < 2; ++axis)
        for (Outlines &paths : all)
            for (Outline &path : paths) {
                long long place = 0, step = 0;
                for (Point &p : path) {
                    const size_t given = next();
                    step += given & 1 ? -static_cast<long long>(given / 2) - 1 : static_cast<long long>(given / 2);
                    place += step;
                    p[axis] = static_cast<double>(place) / 10000;
                }
            }
    if (at != bytes.size()) broken();
    // A page of pictures stays at hand, not everything that was ever looked at.
    if (held_ + points > 1000000) {
        unpacked_.clear();
        held_ = 0;
    }
    held_ += points;
    return unpacked_.emplace(which.group, std::move(all)).first->second.at(which.place);
}

Outlines normalised(const Outlines &paths) {
    const Box box = extent(paths);
    const double width = box[2] - box[0], height = box[3] - box[1];
    Outlines out = paths;
    for (Outline &path : out)
        for (Point &p : path) p = {(p[0] - box[0]) / (width != 0 ? width : 1) * 100, (p[1] - box[1]) / (height != 0 ? height : 1) * 100};
    return out;
}

Json checked_template(const Json &given) {
    const Json *name = member(given, "name"), *category = member(given, "category"), *paths = member(given, "paths");
    const auto worded = [](const Json *value, size_t most) { return value && value->is_string() && !trimmed(value->get<std::string>()).empty() && utf16_length(value->get<std::string>()) <= most; };
    if (!worded(name, 80) || !worded(category, 40) || !paths || !paths->is_array() || paths->empty() || paths->size() > kMostPaths) throw ValueError("Invalid template metadata or paths");
    size_t count = 0;
    for (const Json &path : *paths) {
        if (!path.is_array() || path.size() < 2) throw ValueError("Each template path needs at least two points");
        count += path.size();
        for (const Json &p : path) {
            bool sound = p.is_array() && p.size() == 2;
            for (size_t i = 0; sound && i < 2; ++i) sound = p.at(i).is_number() && std::isfinite(p.at(i).get<double>()) && std::fabs(p.at(i).get<double>()) <= 1e6;
            if (!sound) throw ValueError("Invalid template coordinates");
        }
    }
    if (count > kMostPoints) throw ValueError("Template exceeds 100,000 points");
    Json out = Json::object();
    out["name"] = trimmed(name->get<std::string>());
    out["category"] = trimmed(category->get<std::string>());
    out["paths"] = to_json(normalised(outlines_of(*paths)));
    return out;
}

Json checked_library(const Json &saved, std::string (*new_id)()) {
    Json out = Json::object();
    out["custom"] = Json::array();
    out["favorites"] = Json::array();
    if (saved.is_null()) return out;
    const Json *custom = member(saved, "custom"), *favourites = member(saved, "favorites");
    if (!custom || !custom->is_array() || custom->size() > kMostTemplates || !favourites || !favourites->is_array()) throw ValueError("Invalid saved library");
    for (const Json &each : *custom) {
        Json one = checked_template(each);
        const Json *id = member(each, "id");
        one["id"] = id && id->is_string() ? *id : Json(new_id());
        out["custom"].push_back(std::move(one));
    }
    for (const Json &id : *favourites)
        if (id.is_string()) out["favorites"].push_back(id);
    return out;
}

std::string exported_library(const Json &library) {
    Json out = library;
    out["format"] = kFormat;
    return out.dump();
}

Json imported_library(const std::string &file, const Json &library, const std::vector<Template> &built_in, std::string (*new_id)(), size_t &added) {
    const Json given = Json::parse(file, nullptr, false);
    const Json *format = member(given, "format"), *custom = member(given, "custom"), *favourites = member(given, "favorites");
    if (!format || *format != Json(kFormat) || !custom || !custom->is_array() || custom->size() + library.at("custom").size() > kMostTemplates)
        throw ValueError("Invalid library or more than 200 custom templates");
    Json out = library;
    std::set<std::string> marked, known;
    for (const Json &id : library.at("favorites")) marked.insert(id.get<std::string>());
    for (const Template &each : built_in) known.insert(each.id);
    const auto mark = [&](const std::string &id) {
        if (marked.insert(id).second) out["favorites"].push_back(id);
    };
    std::set<std::string> wanted;
    if (favourites && favourites->is_array())
        for (const Json &id : *favourites)
            if (id.is_string()) {
                wanted.insert(id.get<std::string>());
                if (known.count(id.get<std::string>())) mark(id.get<std::string>());
            }
    for (const Json &each : *custom) {
        Json one = checked_template(each);
        const std::string id = new_id();
        one["id"] = id;
        out["custom"].push_back(std::move(one));
        const Json *before = member(each, "id");
        if (before && before->is_string() && wanted.count(before->get<std::string>())) mark(id);
    }
    added = custom->size();
    return out;
}

Outlines inserted(const Outlines &paths, double aspect, double x, double y, double width, double height) {
    const double ratio = aspect > 0 ? aspect : width / height, across = std::min(width, height * ratio), down = across / ratio;
    Outlines out = paths;
    for (Outline &path : out)
        for (Point &p : path) p = {x + p[0] * across / 100, y + p[1] * down / 100};
    return out;
}

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite
