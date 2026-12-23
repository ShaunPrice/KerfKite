#include "panels.hpp"

#include <QAbstractItemView>
#include <QFileDialog>
#include <QFileInfo>
#include <algorithm>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

QFormLayout *narrow_form(QWidget *owner) {
    auto *form = new QFormLayout(owner);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setVerticalSpacing(5);
    return form;
}

namespace {

void fit(QLabel *label) {
    label->setMinimumHeight(0);
    label->setMinimumHeight(std::max(0, label->heightForWidth(label->width())));
}

// Narrow itself, with a list as wide as its words.
class Choice : public QComboBox {
public:
    void showPopup() override {
        view()->setMinimumWidth(view()->sizeHintForColumn(0) + 30);
        QComboBox::showPopup();
    }
};

class SmallPrint : public QLabel {
protected:
    void resizeEvent(QResizeEvent *event) override {
        QLabel::resizeEvent(event);
        fit(this);
    }
};

}  // namespace

void set_words(QLabel *label, const QString &text) {
    label->setText(text);
    fit(label);
}

QLabel *small_print(const QString &text) {
    auto *label = new SmallPrint;
    label->setWordWrap(true);
    label->setProperty("hint", true);
    label->setText(text);
    return label;
}

QLabel *row_label(const QString &text) {
    auto *label = new QLabel;
    label->setWordWrap(true);
    label->setFixedWidth(126);
    label->resize(126, label->height());
    label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    set_words(label, text);
    return label;
}

QWidget *labelled(QLabel *label, QWidget *field) {
    auto *row = new QWidget;
    auto *line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    line->addWidget(label);
    line->addWidget(field, 1);
    label->setBuddy(field);
    return row;
}

QLabel *heading(const QString &text) {
    auto *label = new QLabel(text);
    label->setStyleSheet("font-weight:bold;color:#5a6b74;padding-top:6px");
    return label;
}

QComboBox *narrow_choice(const char *name, const QString &label, const std::vector<std::pair<QString, QString>> &values) {
    auto *box = new Choice;
    box->setObjectName(name);
    for (const auto &each : values) box->addItem(each.second, each.first);
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(8);
    box->setAccessibleName(label);
    return box;
}

QLineEdit *line_field(const char *name, const QString &label, const QString &value, int most) {
    auto *line = new QLineEdit(value);
    line->setObjectName(name);
    line->setAccessibleName(label);
    line->setMaxLength(most);
    return line;
}

bool attempt(Editor &editor, const std::function<void()> &work) {
    try {
        work();
        return true;
    } catch (const std::exception &e) {
        editor.say(e.what(), true);
        return false;
    }
}

void save_as(Editor &editor, const QString &title, const QString &suggested, const QString &filter, const std::function<std::string()> &bytes) {
    attempt(editor, [&] {
        const std::string all = bytes();  // what cannot be saved is said before a name is asked for
        const QString file = QFileDialog::getSaveFileName(editor.window(), title, suggested, filter);
        if (file.isEmpty()) return;
        write_file(file, all);
        editor.say("Saved " + QFileInfo(file).fileName() + ".");
    });
}

bool change_chosen(Editor &editor, const std::function<void(Json &, Json &)> &change) {
    return editor.act([&] {
        const std::vector<size_t> chosen = editor.selection();
        if (chosen.empty()) throw ValueError("Select an object");
        editor.document().edit([&](Document::Parts &parts) {
            for (const size_t index : chosen) change(parts.objects.at(index), parts.settings);
        });
    });
}

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
