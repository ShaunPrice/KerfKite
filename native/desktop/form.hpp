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
#include <functional>
#include <utility>
#include <vector>

namespace kerfkite {
namespace desktop {

// A full stop or a comma is a decimal point wherever the program runs, never a mark between thousands: 1.5 typed on a
// German computer is not a depth of 15. False when there are more of them than a number has.
inline bool one_decimal_point(QString &words, const QString &point) {
    for (const QChar each : {QChar('.'), QChar(',')})
        if (point != each) {
            if (words.contains(each) && words.contains(point)) return false;
            words.replace(each, point);
        }
    return words.count(point) < 2;
}
inline double typed_number(QString words, bool *sound) {
    QLocale plain = QLocale::c();
    plain.setNumberOptions(QLocale::RejectGroupSeparator);
    words = words.trimmed();
    *sound = one_decimal_point(words, ".");
    return *sound ? plain.toDouble(words, sound) : 0;
}
class NumberBox : public QDoubleSpinBox {
public:
    using QDoubleSpinBox::QDoubleSpinBox;
    QValidator::State validate(QString &words, int &at) const override {
        if (words != specialValueText() && !one_decimal_point(words, locale().decimalPoint())) return QValidator::Invalid;
        return QDoubleSpinBox::validate(words, at);
    }
};
// For a number in a plain line.
class NumberRule : public QDoubleValidator {
public:
    NumberRule(double low, double high, int decimals, QObject *owner) : QDoubleValidator(low, high, decimals, owner) {
        setLocale(QLocale::c());
        setNotation(StandardNotation);
    }
    State validate(QString &words, int &at) const override { return one_decimal_point(words, ".") ? QDoubleValidator::validate(words, at) : Invalid; }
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
