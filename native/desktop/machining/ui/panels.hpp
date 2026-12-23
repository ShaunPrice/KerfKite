// The panels of the CAM and Quote tabs, and what they share.
#ifndef KERFKITE_DESKTOP_MACHINING_PANELS_HPP
#define KERFKITE_DESKTOP_MACHINING_PANELS_HPP

#include <QBoxLayout>
#include <QFormLayout>
#include <QLineEdit>
#include <QPointer>
#include <functional>

#include "../../editor.hpp"
#include "../../form.hpp"
#include "../core/values.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

// A number shown with as many decimals as it has. A value a project brings is shown as it is, inside the range or not.
class Number : public QDoubleSpinBox {
public:
    Number(const char *name, const QString &label, double low, double high, double value, double step = 1, bool whole = false) {
        setObjectName(name);
        setAccessibleName(label);
        setDecimals(whole ? 0 : 6);
        setRange(low, high);
        setSingleStep(step);
        setKeyboardTracking(false);
        setValue(value);
    }
    QString textFromValue(double value) const override { return QString::fromStdString(number_text(value)).replace('.', locale().decimalPoint()); }
    void show_value(double value) {
        if (value < minimum() || value > maximum()) setRange(std::min(minimum(), value), std::max(maximum(), value));
        setValue(value);
    }
};

inline Json as_json(double value) { return value == std::floor(value) && std::fabs(value) < 1e15 ? Json(static_cast<long long>(value)) : Json(value); }

// A form for a narrow column: long labels wrap, and fields take the width there is.
QFormLayout *narrow_form(QWidget *owner = nullptr);
QLabel *row_label(const QString &text);
// Small print over the whole width. It asks for the height its lines need: a column that scrolls would squeeze it.
QLabel *small_print(const QString &text);
void set_words(QLabel *label, const QString &text);  // of a label from row_label or small_print
// A label and its field in a widget of their own, for a row that comes and goes: Qt 6.4's QFormLayout lays rows over
// one another once some have been hidden.
QWidget *labelled(QLabel *label, QWidget *field);
QLabel *heading(const QString &text);
QComboBox *narrow_choice(const char *name, const QString &label, const std::vector<std::pair<QString, QString>> &values);
QLineEdit *line_field(const char *name, const QString &label, const QString &value, int most);

// Runs work outside a change of the drawing; what it throws goes to the message line. True when it did not throw.
bool attempt(Editor &editor, const std::function<void()> &work);
// Asks for a file name and writes it there.
void save_as(Editor &editor, const QString &title, const QString &suggested, const QString &filter, const std::function<std::string()> &bytes);
// A change of every chosen object and the CAM settings, one step to undo. False when it was refused.
bool change_chosen(Editor &editor, const std::function<void(Json &object, Json &settings)> &change);

// The tool a manual change names; the tool library fills it in.
struct ManualTool {
    Number *number;
    QLineEdit *name;
    QComboBox *shape;
};

QWidget *settings_panel(Editor &editor, const std::function<void()> &open_guide);
QWidget *drilling_panel(Editor &editor);
QWidget *ordered_panel(Editor &editor);
QWidget *tabs_panel(Editor &editor);
QWidget *tool_library_panel(Editor &editor, const ManualTool &manual);
QWidget *order_panel(Editor &editor);
QWidget *listing_panel(Editor &editor);
void add_quote_panels(Editor &editor);

class ToolChanges : public QWidget {
public:
    explicit ToolChanges(Editor &editor);
    ManualTool tool() const { return tool_; }
    // The G-code of one stage, and the plan as JSON; each refuses a plan that the drawing has left behind.
    std::string stage_text(size_t index) const;
    std::string plan_text() const;

private:
    void assign();
    void generate();
    void forget();
    const Json &current() const;

    Editor &editor_;
    ManualTool tool_;
    QVBoxLayout *stages_;
    QPushButton *save_;
    Json plan_;
    unsigned long long made_at_ = 0;
};

// The materials guide with its sample notebook, a window of its own. Empty words: its first entries.
void show_materials_guide(Editor &editor, const std::string &tool, const std::string &operation);

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite

#endif
