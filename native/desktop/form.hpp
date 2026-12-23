// Small widgets for the parts' panels. Every field has an object name: tests find it by that.
#ifndef KERFKITE_DESKTOP_FORM_HPP
#define KERFKITE_DESKTOP_FORM_HPP

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <functional>
#include <utility>
#include <vector>

namespace kerfkite {
namespace desktop {

// A number that is only told on when it has been typed whole.
inline QDoubleSpinBox *number_field(const char *name, double low, double high, double value, int decimals = 2, double step = 1, const char *unit = "") {
    auto *box = new QDoubleSpinBox;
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

}  // namespace desktop
}  // namespace kerfkite

#endif
