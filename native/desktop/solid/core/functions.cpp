#include "../../functions.hpp"

#include "assembly.hpp"
#include "exchange.hpp"
#include "kerfkite/errors.hpp"
#include "kerfkite/solid_cad.hpp"
#include "links.hpp"
#include "model.hpp"
#include "sketch.hpp"

namespace kerfkite {
namespace desktop {

namespace {

using namespace solid;

std::vector<int> order_of(const Json &indices) {
    std::vector<int> out;
    for (const Json &one : indices) out.push_back(one.is_null() ? kNew : one.get<int>());
    return out;
}

Bed bed_of(const Json &pair) { return {pair.at(0).get<double>(), pair.at(1).get<double>()}; }

std::string hex(const std::string &bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (const char c : bytes) {
        out += digits[static_cast<unsigned char>(c) >> 4];
        out += digits[static_cast<unsigned char>(c) & 15];
    }
    return out;
}

Json solved(const Json &sketch) {
    Json request = Json::object();
    request["sketch"] = sketch;
    return solid_cad_call("sketch-points", request);
}

// A sketch edited by a list of [action, arguments...], with every answer of the solver at once: what was told after
// each, and the sketch at the end.
Json play_sketch(const Json &a) {
    Sketch sketch(a.at(0), a.at(1));
    Json said = Json::array();
    said.push_back(sketch.begin(solved(sketch.solve().request)));
    const auto text = [](const Json &step, size_t i) { return step.at(i).get<std::string>(); };
    for (const Json &step : a.at(2)) {
        const std::string action = text(step, 0);
        const auto whole = [&](size_t i) { return step.at(i).get<size_t>(); };
        std::string told;
        try {
            const auto ask = [&](const Trial &trial) { told = sketch.take(trial, solved(trial.request)); };
            if (action == "select") sketch.active = step.at(1).get<int>();
            else if (action == "insert") told = sketch.insert(snapped(point(step.at(1)), step.at(2).get<double>(), step.at(3).get<bool>()));
            else if (action == "remove") told = sketch.remove();
            else if (action == "drag") told = sketch.drag_point(snapped(point(step.at(1)), 1, false));
            else if (action == "handle") {
                if (sketch.has_curve(static_cast<size_t>(sketch.active))) told = sketch.drag_handle(whole(1), snapped(point(step.at(2)), 1, false));
            } else if (action == "link") told = sketch.link(step.at(1).get<int>(), text(step, 2));
            else if (action == "release") {
                if (driven(sketch.points.at(static_cast<size_t>(sketch.active)).at(whole(1)))) told = sketch.release(step.at(1).get<int>());
            } else if (action == "align") told = sketch.align(step.at(1).get<int>());
            else if (action == "fillet") ask(sketch.fillet(text(step, 1)));
            else if (action == "sharpen") told = sketch.sharpen();
            else if (action == "curve")
                ask(sketch.curve({{{text(step.at(1), 0), text(step.at(1), 1)}, {text(step.at(1), 2), text(step.at(1), 3)}}}, step.at(2).get<bool>(),
                                 step.at(3).get<bool>()));
            else if (action == "straighten") told = sketch.straighten();
            else if (action == "trim") told = sketch.trim(whole(1), whole(2), step.at(3).get<bool>());
            else if (action == "relation" && (text(step, 1) == "add" || !sketch.constraints.empty()))
                ask(sketch.relation(text(step, 1), whole(2), text(step, 3), whole(4), whole(5), text(step, 6), text(step, 7)));
        } catch (const ValueError &e) {
            told = e.what();
        }
        if (sketch.waiting) try {
            const Trial look = sketch.solve();
            const std::string trouble = sketch.take(look, solved(look.request));
            if (!trouble.empty()) told = trouble;
        } catch (const ValueError &e) {
            told = e.what();
        }
        said.push_back(told + " | " + sketch.freedom() + " | " + sketch.position());
    }
    Json out = sketch.result();
    out["said"] = std::move(said);
    out["coords"] = Json::array();
    for (const P2 &p : sketch.coords) out["coords"].push_back(point(p));
    out["handles"] = sketch.handles;
    return out;
}

Json play_surface(const Json &a) {
    Json surface = a.at(0);
    for (const Json &step : a.at(1)) {
        const std::string action = step.at(0).get<std::string>();
        const auto whole = [&](size_t i) { return step.at(i).get<size_t>(); };
        Json next;
        if (action == "pole") {
            PoleEdit edit{whole(1), whole(2), whole(3), {step.at(4).at(0).get<double>(), step.at(4).at(1).get<double>(), step.at(4).at(2).get<double>()},
                          step.at(5).get<std::string>(), {step.at(6).at(0).get<int>(), step.at(6).at(1).get<int>()}, step.at(7).get<double>()};
            next = with_pole(surface, edit);
        } else if (action == "extend") next = extended(surface, whole(1), step.at(2) == Json("u"));
        else if (action == "join") next = joined(surface, step.at(1).get<std::string>());
        else if (action == "drop") next = without_last_patch(surface);
        else if (action == "continuity") next = with_continuity(surface, whole(1), step.at(2).get<std::string>());
        else if (action == "trim") next = with_trim(surface, step.at(1));
        else if (action == "boundary") next = with_boundary(surface, step.at(1));
        if (!next.is_null()) surface = next;
    }
    return surface;
}

Json play_assembly(const Json &a) {
    Json assembly = read_assembly(&a.at(0)), said = Json::array();
    for (const Json &step : a.at(1)) {
        const auto text = [&](size_t i) { return step.at(i).get<std::string>(); };
        const std::string action = text(0);
        std::string told;
        try {
            if (action == "add") add_part(assembly, step.at(1));
            else if (action == "place") {
                const Json &f = step.at(2);
                const auto field = [&](const char *name) { return f.at(name).get<std::string>(); };
                set_placement(assembly, text(1),
                              {field("parent"), field("kind"), field("origin"), field("rotation"), field("parent-origin"), field("parent-rotation"),
                               field("child-origin"), field("child-rotation"), field("offset"), field("turn")});
            } else if (action == "rename") rename_part(assembly, text(1), text(2));
            else if (action == "remove") remove_part(assembly, text(1));
            else if (action == "relate") add_relation(assembly, text(1), {text(2), text(3), text(4), text(5), text(6), text(7)});
            else if (action == "unrelate") remove_relation(assembly, step.at(1).get<size_t>());
        } catch (const ValueError &e) {
            told = e.what();
        }
        said.push_back(told);
    }
    Json out = Json::object();
    out["assembly"] = assembly;
    out["said"] = said;
    return out;
}

// The routes' answers are given, and a digest is the text itself in hexadecimal.
Json refresh_links(const Json &a) {
    const Json &answers = a.at(5);
    const Route route = [&answers](const char *path, const Json &data) {
        const Json *found = member(answers, path);
        if (!found) throw ValueError(std::string("Refused: ") + path);
        if (std::string(path) != "/api/relief") return *found;
        Json out = *found;  // the settings asked for, shown in the answer
        out["surface"] = data;
        return out;
    };
    Json objects = a.at(0);
    std::vector<std::string> errors;
    apply(objects, refresh(objects, a.at(1).get<std::string>(), a.at(2), a.at(3), bed_of(a.at(4)), route, hex), errors);
    Json out = Json::object();
    out["objects"] = objects;
    out["errors"] = Json(errors);
    return out;
}

}  // namespace

void add_solid_functions(Functions &functions) {
    functions["solid-values.fixed"] = [](const Json &a) { return Json(fixed(a.at(0).get<double>(), a.at(1).get<int>())); };
    functions["solid-values.text"] = [](const Json &a) { return Json(value_text(a.at(0))); };
    functions["solid-values.typed"] = [](const Json &a) { return typed(a.at(0).get<std::string>()); };
    functions["solid-values.base64"] = [](const Json &a) { return Json(base64(a.at(0).get<std::string>())); };
    functions["solid-cad.makeFeature"] = [](const Json &a) { return new_feature(a.at(0).get<std::string>(), a.at(1)); };
    functions["solid-cad.removePoint"] = [](const Json &a) {
        Json feature = a.at(0);
        remove_point(feature, a.at(1).get<size_t>());
        return feature;
    };
    functions["solid-cad.addPoint"] = [](const Json &a) {
        Json feature = a.at(0);
        add_point(feature);
        return feature;
    };
    functions["solid-cad.applyScript"] = [](const Json &a) {
        const Json *overrides = member(a.at(3), "overrides"), *name = member(a.at(3), "name");
        return with_script(a.at(0), a.at(1).get<std::string>(), a.at(2), name ? name->get<std::string>() : std::string(), overrides).model;
    };
    functions["solid-cad.addStep"] = [](const Json &a) { return with_step(a.at(0), a.at(1).get<std::string>()).model; };
    functions["solid-sketch.remapSketchRelations"] = [](const Json &a) { return remap_relations(a.at(0), a.at(1).get<size_t>(), order_of(a.at(2))); };
    functions["solid-sketch.remapSketchCurves"] = [](const Json &a) { return remap_curves(a.at(0), order_of(a.at(1)), a.size() > 2 && a.at(2) == Json(true)); };
    functions["solid-sketch.points"] = [](const Json &a) { return solved(a.at(0)); };
    functions["solid-sketch.edit"] = play_sketch;
    functions["solid-links.geometry"] = [](const Json &a) { return Json(geometry_text(a.at(0), a.size() > 1 && !a.at(1).is_null() ? &a.at(1) : nullptr)); };
    functions["solid-links.place"] = [](const Json &a) { return place(a.at(0), a.at(1), point(a.at(2)), bed_of(a.at(3))); };
    functions["solid-links.stale"] = [](const Json &a) { return Json(stale(a.at(0), a.at(1))); };
    functions["solid-links.refresh"] = refresh_links;
    functions["solid-links.reliefLink"] = [](const Json &a) { return relief_link(a.at(0), a.at(1), a.at(2), hex); };
    functions["cad-exchange.valid"] = [](const Json &a) { return Json(valid_exchange(a.at(0))); };
    functions["cad-exchange.edit"] = play_surface;
    functions["cad-exchange.loop"] = [](const Json &a) { return read_loop(a.at(0).get<std::string>()); };
    functions["assembly.edit"] = play_assembly;
    functions["assembly.report"] = [](const Json &a) { return Json(report_of(a.at(0))); };
}

}  // namespace desktop
}  // namespace kerfkite
