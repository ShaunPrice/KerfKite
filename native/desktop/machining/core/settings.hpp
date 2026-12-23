// What the CAM panels do to a project: the settings an object is given for itself, holding tabs, tools for manual
// changes, drilling patterns, presets, and which fields belong to a head and an operation (app.js, layers.js,
// holding-tabs.js, tool-changes.js, drill-editor.js, pen.js).
#ifndef KERFKITE_DESKTOP_MACHINING_SETTINGS_HPP
#define KERFKITE_DESKTOP_MACHINING_SETTINGS_HPP

#include <set>
#include <string>
#include <vector>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

// The web editor's CAM fields, in its order.
struct Field {
    const char *name;
    bool text;  // a choice kept by name; everything else is a number
};
extern const std::vector<Field> FIELDS;

Json captured(const Json &settings);  // the CAM fields as an object keeps them

void assign_operation(Json &object, const Json &settings);  // its tabs and tool stay
void clear_operation(Json &object);                         // refused while it has tabs

// draft: thickness, width, height, placement ("count" or "positions"), count, positions (text).
Json tab_configuration(const Json &draft, double depth);
void assign_tabs(Json &object, Json &settings, const Json &draft);
void remove_tabs(Json &object);
Json tab_draft(const Json &object, const Json &settings);  // the draft that would assign what the object has
// The request whose prepared paths are the cutter's contours round an object.
Json tab_outline_request(const Json &object, const Json &settings);

void assign_tool(Json &object, const Json &settings, double number, const std::string &name, const std::string &shape);

// pattern: x, y, columns, rows, dx, dy. The new object, with settings of its own.
Json drilling_pattern(const Json &settings, const Json &pattern);

Json preset_of(const Json &settings);
void take_preset(Json &settings, const Json &preset);
void take_pen_defaults(Json &settings);

// What the panel shows for these settings.
struct Panel {
    std::set<std::string> fields;            // the fields that matter
    std::string power, depth, safe, passes;  // their labels
    std::string mode_hint, entry_hint, pattern_hint;
};
Panel panel_of(const Json &settings);

// The materials guide's entry for the work in hand: tool and operation (empty: the guide's first).
struct GuideEntry {
    std::string tool, operation;
};
GuideEntry guide_entry(const Json &settings, const std::string &manual_shape);

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite

#endif
