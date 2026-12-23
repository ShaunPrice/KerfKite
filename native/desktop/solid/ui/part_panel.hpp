// The lists and forms of the 3D CAD tab: parameters, features, the chosen feature, and what is machined from the part.
#ifndef KERFKITE_DESKTOP_SOLID_PART_PANEL_HPP
#define KERFKITE_DESKTOP_SOLID_PART_PANEL_HPP

#include <QWidget>

#include "modeller.hpp"

class QBoxLayout;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QVBoxLayout;

namespace kerfkite {
namespace desktop {
namespace solid {

class PartPanel : public QWidget {
public:
    explicit PartPanel(Modeller &modeller);

private:
    using Set = std::function<void(Json &feature, const QString &text)>;
    using Get = std::function<Json *(Json &feature)>;  // where the value is, made when it is not there yet

    void refresh(bool forms);
    void controls();
    void parameters();
    void features();
    void form();
    void script_fields(QVBoxLayout *column, const Json &feature);
    void points(QVBoxLayout *column, const Json &feature);
    void pattern(QVBoxLayout *column, const Json &feature);
    QLineEdit *field(QBoxLayout *into, const QString &label, const QString &name, const QString &value, const std::function<void(Json &model, const std::string &)> &set);
    void scalar(QBoxLayout *into, const QString &label, const char *key, const Json &feature);
    void vector(QVBoxLayout *into, const QStringList &labels, const QString &name, const Json &values, const Get &at);
    QComboBox *choice(QBoxLayout *into, const QString &label, const char *name, const std::vector<std::pair<QString, QString>> &choices, const QString &now,
                      const std::function<void(Json &feature, const std::string &)> &set);
    QPushButton *button(const char *name, const QString &label, const std::function<void()> &run);
    void change(const std::function<void(Json &feature)> &change);
    void open_sketch();

    Modeller &modeller_;
    int shown_ = -1;  // the feature the form is of
    QVBoxLayout *parameters_, *form_;
    QLineEdit *name_;
    QListWidget *list_;
    QComboBox *kind_;
    QPushButton *undo_, *redo_;
};

class MachiningPanel : public QWidget {
public:
    explicit MachiningPanel(Modeller &modeller);

private:
    void arrange();

    Modeller &modeller_;
    QComboBox *process_, *source_;
    QWidget *contour_;
    QDoubleSpinBox *slice_;
    QPushButton *transfer_;
};

// In Properties: what the chosen object is made from, and the way out of it.
class LinkPanel : public QWidget {
public:
    explicit LinkPanel(Modeller &modeller);

private:
    void refresh();

    Modeller &modeller_;
    QLabel *report_;
    QPushButton *detach_;
};

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite

#endif
