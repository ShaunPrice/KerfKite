// Small widgets for the parts' panels. Every field has an object name: tests find it by that.
#ifndef KERFKITE_DESKTOP_FORM_HPP
#define KERFKITE_DESKTOP_FORM_HPP

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDoubleValidator>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScreen>
#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace kerfkite {
namespace desktop {

// A number as it was typed, on any computer: a point or a comma before the decimals, and nothing between the
// thousands. Qt's own reading takes the other of the two for a thousands separator, and 0.5 becomes 5 on a German
// computer, as 0,5 does on an English one.
inline double typed_number(QString text, bool *sound) {
    text = text.trimmed().replace(',', '.');
    const double value = text.toDouble(sound);
    if (!std::isfinite(value)) *sound = false;
    return value;
}

// For a line of text that holds a number.
class NumberRule : public QDoubleValidator {
public:
    NumberRule(double low, double high, int decimals, QObject *parent) : QDoubleValidator(low, high, decimals, parent) {
        setLocale(QLocale::c());
        setNotation(StandardNotation);
    }
    State validate(QString &text, int &at) const override {
        text.replace(',', '.');
        return QDoubleValidator::validate(text, at);
    }
};

// Every field for a number is one of these.
class NumberBox : public QDoubleSpinBox {
public:
    using QDoubleSpinBox::QDoubleSpinBox;
    QValidator::State validate(QString &text, int &at) const override {
        if (!specialValueText().isEmpty() && text == specialValueText()) return QDoubleSpinBox::validate(text, at);
        const QString point = locale().decimalPoint();
        text.replace(point, ".").replace(',', '.');
        const auto marks = text.count('.');
        text.replace('.', point);
        if (marks > 1) return QValidator::Invalid;
        const QValidator::State state = QDoubleSpinBox::validate(text, at);
        bool sound = false;
        // More decimals than are kept: to be rounded, not to lose the point and gain a digit.
        if (state == QValidator::Invalid && marks) number_in(text, &sound);
        return sound ? QValidator::Intermediate : state;
    }
    void fixup(QString &text) const override {
        bool sound = false;
        const double value = number_in(text, &sound);
        if (sound) text = prefix() + textFromValue(value) + suffix();
        else QDoubleSpinBox::fixup(text);
    }

private:
    double number_in(QString text, bool *sound) const {
        if (text.startsWith(prefix())) text.remove(0, prefix().size());
        if (text.endsWith(suffix())) text.chop(suffix().size());
        const double value = locale().toDouble(text.trimmed(), sound);
        if (!*sound && text.trimmed().endsWith(locale().decimalPoint())) return locale().toDouble(text.trimmed().chopped(1), sound);
        return value;
    }
};

// A number that is only told on when it has been typed whole.
inline QDoubleSpinBox *number_field(const char *name, double low, double high, double value, int decimals = 2, double step = 1, const char *unit = "") {
    auto *box = new NumberBox;
    box->setObjectName(name);
    box->setDecimals(decimals);
    box->setRange(low, high);
    box->setSingleStep(step);
    box->setKeyboardTracking(false);
    if (*unit) box->setSuffix(QString(" ") + unit);
    box->setValue(value);
    return box;
}

inline QComboBox *choice_field(const char *name, const std::vector<std::pair<QString, QString>> &values_and_labels) {
    auto *box = new QComboBox;
    box->setObjectName(name);
    for (const auto &each : values_and_labels) box->addItem(each.second, each.first);
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(12);
    return box;
}

inline QPushButton *push(const char *name, const QString &label, QObject *owner, const std::function<void()> &run) {
    auto *made = new QPushButton(label);
    made->setObjectName(name);
    made->setAutoDefault(false);
    QObject::connect(made, &QPushButton::clicked, owner, [run] { run(); });
    return made;
}

inline QLabel *hint(const QString &text) {
    auto *made = new QLabel(text);
    made->setWordWrap(true);
    made->setProperty("hint", true);
    return made;
}

// The size a window opens with: no larger than its screen has room for, with its title.
inline void open_at(QWidget *window, int width, int height) {
    const QSize room = window->screen()->availableGeometry().size() - QSize(16, 48);
    window->resize(std::min(width, room.width()), std::min(height, room.height()));
}

// Shows a label's words as an error or not: the window's style sheet has a colour for it, light or dark.
inline void mark_error(QLabel *label, bool error) {
    if (label->property("error").isValid() && label->property("error").toBool() == error) return;
    label->setProperty("error", error);
    label->setStyleSheet(label->styleSheet());  // read again
}

}  // namespace desktop
}  // namespace kerfkite

#endif
