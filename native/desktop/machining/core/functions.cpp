#include "../../functions.hpp"

#include <limits>

#include "../../document.hpp"
#include "kerfkite/errors.hpp"
#include "laser_order.hpp"
#include "materials.hpp"
#include "quote.hpp"
#include "settings.hpp"
#include "tabs.hpp"
#include "tool_library.hpp"
#include "values.hpp"

namespace kerfkite {
namespace desktop {

using namespace machining;

namespace {

const Json &given(const Json &arguments, size_t at) {
    static const Json none;
    return at < arguments.size() ? arguments.at(at) : none;
}
std::string word(const Json &arguments, size_t at) { return given(arguments, at).is_string() ? given(arguments, at).get<std::string>() : std::string(); }
std::array<double, 3> three(const Json *values) {
    std::array<double, 3> out;
    for (size_t i = 0; i < 3; ++i)
        out[i] = values && values->is_array() && values->size() == 3 ? number_from(&values->at(i)) : std::numeric_limits<double>::quiet_NaN();
    return out;
}
Json named(const std::vector<Named> &all) {
    Json out = Json::object();
    for (const Named &each : all) out[each.id] = each.name;
    return out;
}

Json order(const Json &arguments) {
    OrderOptions options;
    const Json &choices = given(arguments, 2);
    options.nearest = truthy(member(choices, "nearest"));
    options.inside = truthy(member(choices, "inside"));
    options.dedupe = truthy(member(choices, "dedupe"));
    std::vector<std::string> layers;
    for (const Json &layer : given(arguments, 1)) layers.push_back(layer.get<std::string>());
    OrderReport report;
    Json out = Json::object();
    out["job"] = plan_order(given(arguments, 0), layers, options, report);
    Json told = Json::object();
    told["before"] = report.before;
    told["after"] = report.after;
    told["removed"] = report.removed;
    told["skipped"] = report.skipped;
    told["oversize"] = report.oversize;
    out["report"] = std::move(told);
    return out;
}

// One step of a panel on a project: (project, object, step, with). The project's text afterwards.
Json step(const Json &arguments) {
    Document document;
    document.load(given(arguments, 0).dump());
    const size_t index = given(arguments, 1).get<size_t>();
    const std::string what = word(arguments, 2);
    const Json &with = given(arguments, 3);
    document.edit([&](Document::Parts &parts) {
        const auto object = [&]() -> Json & { return parts.objects.at(index); };
        if (what == "assign")
            assign_operation(object(), parts.settings);
        else if (what == "clear")
            clear_operation(object());
        else if (what == "tabs")
            assign_tabs(object(), parts.settings, with);
        else if (what == "no-tabs")
            remove_tabs(object());
        else if (what == "tool")
            assign_tool(object(), parts.settings, number_from(member(with, "number")), words(with, "name"), words(with, "shape"));
        else if (what == "drill") {
            Json made = drilling_pattern(parts.settings, with);
            made["designLayerId"] = "default";
            parts.objects.push_back(std::move(made));
        } else if (what == "preset")
            take_preset(parts.settings, with);
        else if (what == "pen")
            take_pen_defaults(parts.settings);
        else
            throw ValueError("No such step");
    });
    return Json::parse(document.save());
}

// The job request the desktop editor sends for a project's text, and what it says of the cut order.
Json request(const Json &arguments) {
    Document document;
    document.load(given(arguments, 0).dump());
    Json out = Json::object(), job = document.project();
    out["order"] = plan_request(document, job);
    out["request"] = std::move(job);
    return out;
}

Json panel(const Json &arguments) {
    const Panel shown = panel_of(given(arguments, 0));
    Json out = Json::object(), fields = Json::array();
    for (const std::string &name : shown.fields) fields.push_back(name);
    out["fields"] = std::move(fields);
    for (const auto &[name, value] : {std::pair{"power", &shown.power},
                                      {"depth", &shown.depth},
                                      {"safe", &shown.safe},
                                      {"passes", &shown.passes},
                                      {"mode", &shown.mode_hint},
                                      {"entry", &shown.entry_hint},
                                      {"pattern", &shown.pattern_hint}})
        out[name] = *value;
    return out;
}

}  // namespace

void add_machining_functions(Functions &all) {
    all["laser-order.plan"] = order;
    all["machining.step"] = step;
    all["machining.request"] = request;
    // The file the desktop editor writes for a project it has opened.
    all["document.saved"] = [](const Json &arguments) {
        Document document;
        document.load(given(arguments, 0).dump());
        return Json::parse(document.save());
    };
    all["machining.panel"] = panel;
    all["machining.fields"] = [](const Json &) {
        Json out = Json::array();
        for (const Field &field : FIELDS) out.push_back(field.name);
        return out;
    };
    all["machining.guide"] = [](const Json &a) {
        const GuideEntry entry = guide_entry(given(a, 0), word(a, 1));
        Json out = Json::object();
        out["tool"] = entry.tool;
        out["operation"] = entry.operation;
        return out;
    };
    all["machining.fixed"] = [](const Json &a) { return Json(fixed(given(a, 0).get<double>(), given(a, 1).get<int>())); };
    all["machining.text"] = [](const Json &a) { return Json(number_text(given(a, 0).get<double>())); };
    all["machining.hypot"] = [](const Json &a) { return Json(hypotenuse(given(a, 0).get<double>(), given(a, 1).get<double>())); };
    all["tab-placement.stations"] = [](const Json &a) {
        const Stations contour = stations(given(a, 0));
        Json out = Json::object(), edges = Json::array();
        for (const Stations::Edge &e : contour.edges) {
            Json edge = Json::object();
            for (const auto &[name, value] : {std::pair{"x", e.x}, {"y", e.y}, {"dx", e.dx}, {"dy", e.dy}, {"span", e.span}, {"at", e.at}}) edge[name] = value;
            edges.push_back(std::move(edge));
        }
        out["edges"] = std::move(edges);
        out["length"] = contour.length;
        return out;
    };
    all["tab-placement.projectStation"] = [](const Json &a) {
        const Station found = nearest_station(stations(given(a, 0)), given(a, 1).get<double>(), given(a, 2).get<double>());
        Json out = Json::object();
        out["fraction"] = found.fraction;
        out["distance"] = found.distance;
        return out;
    };
    all["tab-placement.atStation"] = [](const Json &a) { return Json(at_station(stations(given(a, 0)), given(a, 1).get<double>())); };
    all["tool-library.tool"] = [](const Json &a) { return library_tool(given(a, 0)); };
    all["tool-library.machine"] = [](const Json &a) { return library_machine(given(a, 0)); };
    all["tool-library.library"] = [](const Json &a) { return tool_library(given(a, 0)); };
    all["tool-library.starter"] = [](const Json &) { return starter_library(); };
    all["tool-library.names"] = [](const Json &) {
        Json out = Json::object();
        out["shapes"] = named(TOOL_SHAPES);
        out["rigidity"] = named(RIGIDITIES);
        out["cuts"] = named(CUTS);
        out["materials"] = named(STOCKS);
        return out;
    };
    all["tool-library.recommend"] = [](const Json &a) {
        const Json &options = given(a, 3), *depth = member(options, "depth");
        const Json result = recommend(given(a, 0), word(a, 1), given(a, 2), words(options, "cut", "profile"), depth ? *depth : Json(1));
        Json out = Json::object();
        out["result"] = result;
        out["fields"] = recommended_fields(result);
        out["text"] = recommendation_text(result);
        return out;
    };
    all["cycle-time.timing"] = [](const Json &a) {
        const Cycle cycle = cycle_time(given(a, 0), three(member(given(a, 1), "rapid")), three(member(given(a, 1), "start")), word(a, 2), word(a, 3));
        Json out = Json::object();
        out["cut"] = cycle.cut;
        out["travel"] = cycle.travel;
        out["dwell"] = cycle.dwell;
        return out;
    };
    all["cycle-time.calibrated"] = [](const Json &a) {
        const Json &r = given(a, 0);
        return Json(cycle_factor({r.at("cut").get<double>(), r.at("travel").get<double>(), r.at("dwell").get<double>()}, number_from(&given(a, 1))));
    };
    all["business.estimate"] = [](const Json &a) { return estimate(given(a, 0)); };
    all["materials-data.all"] = [](const Json &) { return catalogue(); };
    all["materials-guide.assessment"] = [](const Json &a) {
        const Assessment found = assess(*entry_of(catalogue().at("materials"), word(a, 0)), word(a, 1), word(a, 2));
        Json out = Json::object();
        out["status"] = found.status;
        out["advice"] = found.advice;
        return out;
    };
    all["materials-notebook.validate"] = [](const Json &a) { return checked_sample(given(a, 0)); };
}

}  // namespace desktop
}  // namespace kerfkite
