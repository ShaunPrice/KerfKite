#include "../../functions.hpp"

#include "commands.hpp"
#include "finder.hpp"
#include "lessons.hpp"
#include "macros.hpp"

namespace kerfkite {
namespace desktop {

namespace {

using namespace workbench;

std::string s(const Json &value) { return value.get<std::string>(); }
double n(const Json &value) { return value.get<double>(); }
Words tokens(const Json &value) { return value.get<std::vector<std::string>>(); }

const Lesson &lesson(const Json &mode) {
    for (const Lesson &each : kLessons)
        if (Json(each.mode) == mode) return each;
    return kLessons[0];
}

}  // namespace

void add_workbench_functions(Functions &f) {
    f["cad-commands.numeric"] = [](const Json &a) {
        Json out = Json::array();
        for (const double each : numeric(tokens(a.at(0)))) out.push_back(each);
        return out;
    };
    f["cad-commands.drawingInstruction"] = [](const Json &a) { return drawing_instruction(s(a.at(0)), tokens(a.at(1)), n(a.at(2)), n(a.at(3))); };
    f["cad-commands.viewInstruction"] = [](const Json &a) { return view_instruction(s(a.at(0)), tokens(a.at(1))); };
    f["cad-commands.macroCommands"] = [](const Json &a) { return macro_commands(s(a.at(0)), a.at(1), n(a.at(2)), n(a.at(3))); };
    f["cad-commands.macroCall"] = [](const Json &a) { return macro_call(words_of(s(a.at(0)))); };
    f["cad-commands.drawingMap"] = [](const Json &a) { return map_drawing(a.at(0), a.at(1), a.at(2)); };
    f["cad-commands.placeOnBed"] = [](const Json &a) { return place_on_bed(a.at(0), n(a.at(1)), n(a.at(2))); };
    f["cad-commands.sizes"] = [](const Json &a) { return Json(sizes(a.at(0))); };
    f["cad-commands.examples"] = [](const Json &) {
        Json out = Json::object();
        for (const Example &each : kExamples) out[each.key] = each.source;
        return out;
    };
    f["cad-macros.starters"] = [](const Json &) { return starter_macros(); };
    f["cad-macros.validateMacro"] = [](const Json &a) { return validate_macro(a.at(0)); };
    f["cad-macros.parseLibrary"] = [](const Json &a) { return parse_library(s(a.at(0))); };
    f["cad-macros.uniqueName"] = [](const Json &a) { return Json(unique_name(s(a.at(0)), a.at(1))); };
    f["cad-macros.merge"] = [](const Json &a) { return merge_macros(a.at(0), a.at(1)); };
    f["cad-macros.withValues"] = [](const Json &a) { return with_values(a.at(0), a.at(1)); };
    f["cad-views.fitDrawing"] = [](const Json &a) {
        std::vector<Box> boxes;
        for (const Json &each : a.at(0)) boxes.push_back({n(each.at(0)), n(each.at(1)), n(each.at(2)), n(each.at(3))});
        const std::vector<Box> found = frame(boxes);
        if (found.empty()) return Json();
        Json out = Json::array();
        for (const double each : found[0]) out.push_back(each);
        return out;
    };
    f["tool-finder.search"] = [](const Json &a) {
        std::vector<Named> items;
        for (const Json &each : a.at(0)) items.push_back({s(each.at("label")), s(each.at("scope")), s(each.at("keywords")), each.at("isTab").get<bool>()});
        Json out = Json::array();
        for (const size_t each : search(items, s(a.at(1)))) out.push_back(each);
        return out;
    };
    f["machining-lessons.project"] = [](const Json &a) { return lesson_project(lesson(a.at(0)), n(a.at(1))); };
    f["machining-lessons.feedback"] = [](const Json &a) { return Json(lesson_feedback(lesson(a.at(0)), n(a.at(1)))); };
    f["machining-lessons.metrics"] = [](const Json &a) { return Json(lesson_metrics(a.at(0), n(a.at(1)))); };
    f["machining-lessons.lessons"] = [](const Json &) {
        Json out = Json::object();
        for (const Lesson &each : kLessons) {
            Json row = Json::object();
            row["title"] = each.title;
            row["task"] = each.task;
            row["label"] = each.label;
            row["initial"] = each.initial;
            row["min"] = each.low;
            row["max"] = each.high;
            row["step"] = each.step;
            out[each.mode] = std::move(row);
        }
        return out;
    };
    f["machining-lessons.trim"] = [](const Json &a) { return trim_lesson(s(a.at(0)), s(a.at(1))); };
    f["machining-lessons.loft"] = [](const Json &a) { return loft_lesson(n(a.at(0)), n(a.at(1)), n(a.at(2))); };
    f["guides.headings"] = [](const Json &a) {
        Json out = Json::array();
        for (const Heading &each : headings(s(a.at(0)))) {
            Json row = Json::object();
            row["level"] = each.level;
            row["title"] = each.title;
            row["anchor"] = each.anchor;
            out.push_back(std::move(row));
        }
        return out;
    };
}

}  // namespace desktop
}  // namespace kerfkite
