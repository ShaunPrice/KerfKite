#include <QFormLayout>
#include <map>

#include "../../editor.hpp"
#include "../../form.hpp"

namespace kerfkite {
namespace desktop {

namespace {

const struct {
    const char *name, *label;
    double low, high, step;
    int decimals;
} kNumbers[] = {
    {"width", "Work area width", 1, 2000, 10, 1},      {"height", "Work area height", 1, 2000, 10, 1}, {"stock_thickness", "Stock thickness", 0.01, 200, 1, 2},
    {"tool_diameter", "Cutter diameter", 0.01, 100, 0.1, 3}, {"depth", "Total depth", 0.01, 50, 0.5, 2}, {"step", "Depth per pass", 0.01, 50, 0.1, 2},
    {"stepover", "Pocket stepover", 0.01, 100, 0.1, 2}, {"feed", "Feed (mm/min)", 1, 30000, 50, 0},     {"plunge", "Plunge (mm/min)", 1, 10000, 10, 0},
    {"power", "Spindle or laser S", 0, 100000, 100, 0}, {"safe", "Safe height", 0.1, 100, 1, 1},        {"passes", "Passes", 1, 100, 1, 0},
};
const struct {
    const char *name, *label;
    std::vector<std::pair<QString, QString>> values;
} kChoices[] = {
    {"mode", "Head", {{"router", "Router"}, {"laser", "Laser"}, {"knife", "Drag knife"}, {"pen", "Pen"}}},
    {"operation",
     "Operation",
     {{"line", "Along the line"}, {"outside", "Outside profile"}, {"inside", "Inside profile"}, {"pocket", "Pocket"}, {"fill", "Hatch fill"}, {"vcarve", "V-carve"},
      {"drill", "Drill circles"}}},
    {"protocol",
     "Controller",
     {{"grbl", "GRBL"}, {"xpro-v5", "xPRO V5"}, {"marlin", "Marlin"}, {"fluidnc", "FluidNC"}, {"grblhal", "grblHAL"}, {"linuxcnc", "LinuxCNC (file)"},
      {"mach3", "Mach3 (file)"}, {"uccnc", "UCCNC (file)"}, {"mach4", "Mach4 (file)"}}},
};

class Settings : public QWidget {
public:
    explicit Settings(Editor &editor) : editor_(editor) {
        auto *form = new QFormLayout(this);
        for (const auto &choice : kChoices) {
            QComboBox *box = choice_field(choice.name, choice.values);
            choices_[choice.name] = box;
            form->addRow(choice.label, box);
            QObject::connect(box, &QComboBox::activated, &editor, [this, box, name = std::string(choice.name)] {
                editor_.act([&] { editor_.document().set(name, Json(text(box->currentData().toString()))); });
            });
        }
        for (const auto &number : kNumbers) {
            QDoubleSpinBox *box = number_field(number.name, number.low, number.high, number.low, number.decimals, number.step);
            numbers_[number.name] = box;
            form->addRow(number.label, box);
            QObject::connect(box, &QDoubleSpinBox::valueChanged, &editor, [this, name = std::string(number.name)](double value) {
                if (!showing_)
                    editor_.act([&] { editor_.document().set(name, value == static_cast<long long>(value) ? Json(static_cast<long long>(value)) : Json(value)); });
            });
        }
        QObject::connect(&editor, &Editor::changed, this, [this] { show(); });
        // A connected controller keeps the kind it was connected as.
        QObject::connect(&editor, &Editor::status_changed, this, [this] { choices_["protocol"]->setEnabled(!bool_of(editor_.status(), "connected")); });
    }

private:
    void show() {
        showing_ = true;
        for (auto &number : numbers_) number.second->setValue(editor_.document().number(number.first));
        for (auto &choice : choices_) choice.second->setCurrentIndex(choice.second->findData(text(string_of(editor_.document().settings(), choice.first.c_str()))));
        showing_ = false;
    }

    Editor &editor_;
    std::map<std::string, QDoubleSpinBox *> numbers_;
    std::map<std::string, QComboBox *> choices_;
    bool showing_ = false;
};

}  // namespace

void add_machining(Editor &editor) { editor.add_section(Tab::Cam, "Operation", new Settings(editor)); }

}  // namespace desktop
}  // namespace kerfkite
