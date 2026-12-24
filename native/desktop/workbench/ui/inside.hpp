// The workbench's own windows, made when they are first opened and kept with the editor.
#ifndef KERFKITE_DESKTOP_WORKBENCH_INSIDE_HPP
#define KERFKITE_DESKTOP_WORKBENCH_INSIDE_HPP

#include <map>

#include "views.hpp"
#include "workbench.hpp"

namespace kerfkite {
namespace desktop {

class SidePanel;
class Scripts;      // commands.cpp: what the command line, the script editor and the macros do to the design
class ScriptEditor;
class CommandBar;
class MacroLibrary;  // macros.cpp
class Finder;        // finder.cpp
class Guides;        // guides.cpp
class Lessons;       // lessons.cpp

struct Inside : QObject {
    explicit Inside(Editor &editor) : QObject(&editor) {}
    CadLinks links;
    Views *views = nullptr;
    Scripts *scripts = nullptr;
    CommandBar *bar = nullptr;
    ScriptEditor *script = nullptr;
    MacroLibrary *macros = nullptr;
    Finder *finder = nullptr;
    Guides *guides = nullptr;
    Lessons *lessons = nullptr;
};
Inside &inside(Editor &);

void add_commands(Editor &);  // the bar over the drawing
void add_macros(Editor &);
void add_finder(Editor &);
void add_guides(Editor &);
void add_lessons(Editor &);
void add_assistant(Editor &);
void add_shortcuts(Editor &);
void focus_command(Editor &);
// The pendant has the keyboard: letters and arrows typed at the drawing are not commands.
bool pendant_has_keys(Editor &);

// What an operator calls a field or a button: its accessible name, its label, its own words or its tip.
using ControlNames = std::map<const QWidget *, QString>;
ControlNames control_names(const QWidget *window);  // of the fields that have a label
QString control_name(const QWidget *widget, const ControlNames &labels);
bool is_control(const QWidget *widget);
std::vector<SidePanel *> side_panels(Editor &);  // the design's, then the machine's

}  // namespace desktop
}  // namespace kerfkite

#endif
