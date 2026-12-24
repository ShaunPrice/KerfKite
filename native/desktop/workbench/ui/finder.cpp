// Find a tool (tool-finder.js): every tab, field, button and menu entry by its name. Choosing one shows it and gives
// it the keyboard; it never presses anything.
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QBoxLayout>
#include <QComboBox>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSlider>
#include <QToolButton>
#include <map>

#include "../../form.hpp"
#include "../../side_panel.hpp"
#include "../core/finder.hpp"
#include "inside.hpp"

namespace kerfkite {
namespace desktop {

namespace {

// Small letters and digits, without accents.
QString folded(const QString &text) {
    QString out;
    for (const QChar c : text.normalized(QString::NormalizationForm_D).toLower())
        if (c.category() != QChar::Mark_NonSpacing) out += c.isLetterOrNumber() ? c : QChar(' ');
    return out.simplified();
}

// Other words an operator may use, by object name: the web editor's names, and this one's where they differ.
QString other_words(const QString &name) {
    static const std::map<QString, QString> words = {{"cornerStart", "trim intersect crossing lines join corner"},
                                                     {"svgImport", "vector drawing import svg file"},
                                                     {"label-add", "numbered serial label series QR barcode"},
                                                     {"openLibrary", "stock templates artwork library"},
                                                     {"phone-enable", "android wifi smartphone pendant pairing"},
                                                     {"materialGuideCam", "material stock cutting guide"},
                                                     {"placement-group", "layout group selected shapes"},
                                                     {"gear", "cog spur gear teeth"},
                                                     {"polygon", "sides polygon"},
                                                     {"rect", "box rectangle"},
                                                     {"rectangle", "box rectangle"},
                                                     {"ellipse", "circle oval ellipse"},
                                                     {"help_centre", "guide manual documentation"},
                                                     {"lessons", "tutorial learn practice"},
                                                     {"assistant", "claude chatgpt ai mcp"},
                                                     {"cad_script", "openscad scad model code"},
                                                     {"cad_macros", "recipe parametric repeat"}};
    const auto found = words.find(name);
    return found == words.end() ? QString() : found->second;
}

struct Tool {
    QPointer<QWidget> widget;  // a tab's button, or what has the keyboard
    QPointer<QAction> action;
    QPointer<QMenu> menu;      // that shows the action
    QPointer<Section> section;
    QString tab, name, context;
};

}  // namespace

ControlNames control_names(const QWidget *window) {
    ControlNames out;
    for (const QLabel *label : window->findChildren<QLabel *>())
        if (label->buddy()) out[label->buddy()] = QString(label->text()).remove('&').remove(QRegularExpression("<[^>]*>"));
    return out;
}

QString control_name(const QWidget *widget, const ControlNames &labels) {
    if (!widget->accessibleName().isEmpty()) return widget->accessibleName();
    const auto label = labels.find(widget);
    if (label != labels.end()) return label->second;
    if (const auto *button = qobject_cast<const QAbstractButton *>(widget); button && !button->text().isEmpty()) return QString(button->text()).remove('&').remove("…");
    if (!widget->toolTip().isEmpty()) return widget->toolTip();
    if (const auto *line = qobject_cast<const QLineEdit *>(widget)) return line->placeholderText();
    return QString();
}

bool is_control(const QWidget *widget) {
    return qobject_cast<const QAbstractButton *>(widget) || qobject_cast<const QLineEdit *>(widget) || qobject_cast<const QComboBox *>(widget) ||
           qobject_cast<const QAbstractSpinBox *>(widget) || qobject_cast<const QPlainTextEdit *>(widget) || qobject_cast<const QAbstractItemView *>(widget) ||
           qobject_cast<const QSlider *>(widget);
}

std::vector<SidePanel *> side_panels(Editor &editor) {
    std::vector<SidePanel *> out;
    for (const char *name : {"design_tabs", "machine_tabs"})
        if (auto *panel = editor.window()->findChild<SidePanel *>(name)) out.push_back(panel);
    return out;
}

class Finder : public Beside {
public:
    explicit Finder(Editor &editor) : Beside(editor, "toolFinder", "Find a tool", {520, 460}) {
        auto *column = new QVBoxLayout(this);
        query_ = new QLineEdit;
        query_->setObjectName("toolFinderQuery");
        query_->setClearButtonEnabled(true);
        auto *label = new QLabel("&Tool, setting or tab");
        label->setBuddy(query_);
        column->addWidget(label);
        column->addWidget(query_);
        results_ = new QListWidget;
        results_->setObjectName("toolFinderResults");
        results_->setAccessibleName("Matching tools");
        results_->setFocusPolicy(Qt::NoFocus);
        results_->setUniformItemSizes(true);
        column->addWidget(results_, 1);
        empty_ = hint("No tools match this search.");
        empty_->setObjectName("toolFinderEmpty");
        column->addWidget(empty_);
        QObject::connect(query_, &QLineEdit::textChanged, this, [this] { search(); });
        QObject::connect(results_, &QListWidget::itemClicked, this, [this] { choose(); });
        query_->installEventFilter(this);
    }

    void begin() {
        if (!isVisible()) {
            collect();
            query_->clear();
            search();
        }
        bring();
        query_->setFocus();
        query_->selectAll();
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() != QEvent::KeyPress) return false;
        auto *key = static_cast<QKeyEvent *>(event);
        const int count = results_->count(), step = key->key() == Qt::Key_Down ? 1 : key->key() == Qt::Key_Up ? -1 : 0;
        if (step) {
            if (count) results_->setCurrentRow((results_->currentRow() + step + count) % count);
            return true;
        }
        if (key->key() != Qt::Key_Return && key->key() != Qt::Key_Enter) return false;
        // A key held down goes no further than this list: what it finds is not pressed by it.
        if (!key->isAutoRepeat()) choose();
        return true;
    }

private:
    void add(Tool tool, bool tab = false) {
        if (tool.name.isEmpty()) return;
        QString id = tool.action ? tool.action->objectName() : tool.widget->objectName();
        const QString words = other_words(id);
        for (qsizetype i = id.size() - 1; i > 0; --i)
            if (id[i].isUpper() && id[i - 1].isLower()) id.insert(i, ' ');
        named_.push_back({text(folded(tool.name)), text(folded(tool.context)), text(folded(id + ' ' + words)), tab});
        tools_.push_back(std::move(tool));
    }

    void collect() {
        tools_.clear();
        named_.clear();
        QWidget *window = editor_.window();
        labels_ = control_names(window);
        for (SidePanel *panel : side_panels(editor_)) {
            for (auto *button : panel->findChildren<QToolButton *>(QString(), Qt::FindDirectChildrenOnly)) {
                if (!button->objectName().startsWith("tab_")) continue;
                Tool tab;
                tab.widget = button;
                tab.tab = button->objectName();
                tab.name = button->text();
                tab.context = "Workspace tab";
                add(tab, true);
                if (QWidget *page = panel->page(button)) fields(page, page, button->objectName(), button->text());
            }
        }
        if (auto *machine = window->findChild<QWidget *>("machine_bar")) fields(machine, machine, QString(), "Machine");
        for (QAction *action : editor_.actions()) {
            Tool entry;
            entry.action = action;
            entry.name = action->text().remove('&').remove("…");
            for (QObject *owner : action->associatedObjects())
                if (auto *menu = qobject_cast<QMenu *>(owner)) entry.menu = menu;
            if (!entry.menu || !action->isVisible()) continue;
            QStringList path;
            for (QMenu *menu = entry.menu; menu; menu = qobject_cast<QMenu *>(menu->parentWidget())) path.prepend(menu->title().remove('&'));
            entry.context = path.join(" › ") + " menu";
            add(entry);
        }
    }

    void fields(QWidget *page, QWidget *inside, const QString &tab, const QString &title) {
        for (auto *widget : inside->findChildren<QWidget *>()) {
            // Not the pieces a spin box or a list is made of, which have Qt's own names or none.
            if (!is_control(widget) || widget->objectName().isEmpty() || widget->objectName().startsWith("qt_") || !widget->isEnabledTo(page)) continue;
            Tool tool;
            bool shown = true;
            for (QWidget *at = widget; at && at != page && shown; at = at->parentWidget()) {
                auto *section = qobject_cast<Section *>(at->parentWidget());
                if (section) tool.section = section;
                shown = !at->isHidden() || section;  // a folded section still counts
            }
            if (!shown) continue;
            tool.widget = widget;
            tool.tab = tab;
            tool.name = control_name(widget, labels_);
            const QString heading = tool.section ? tool.section->title() : QString();
            tool.context = heading.isEmpty() || heading == tool.name ? title : title + " › " + heading;
            add(std::move(tool));
        }
    }

    void search() {
        found_ = workbench::search(named_, text(folded(query_->text())));
        results_->clear();
        for (const size_t index : found_) results_->addItem(tools_[index].name + "   ·   " + tools_[index].context);
        results_->setVisible(!found_.empty());
        empty_->setVisible(found_.empty());
        if (!found_.empty()) results_->setCurrentRow(0);
    }

    void choose() {
        const int row = results_->currentRow();
        if (row < 0 || row >= static_cast<int>(found_.size())) return;
        const Tool tool = tools_[found_[static_cast<size_t>(row)]];
        hide();
        editor_.window()->activateWindow();
        if (tool.action) return show_entry(tool);
        if (!tool.widget) return;
        if (!tool.tab.isEmpty()) open_tab(editor_, tool.tab);
        if (tool.section) tool.section->open(true);
        for (QWidget *at = tool.widget->parentWidget(); at; at = at->parentWidget())
            if (auto *area = qobject_cast<QScrollArea *>(at)) area->ensureWidgetVisible(tool.widget);
        tool.widget->setFocus(Qt::ShortcutFocusReason);
    }

    // Opens the menu with the entry marked. Where menus are the system's own, says where it is.
    void show_entry(const Tool &tool) {
        const auto *bar = editor_.window()->findChild<QMenuBar *>();
        if (!tool.menu || !bar || bar->isNativeMenuBar()) return editor_.say(tool.name + " is in the " + tool.context + ".");
        QMenu *top = tool.menu;
        while (auto *above = qobject_cast<QMenu *>(top->parentWidget())) top = above;
        const QRect at = bar->actionGeometry(top->menuAction());
        tool.menu->popup(bar->mapToGlobal(at.bottomLeft()));
        tool.menu->setActiveAction(tool.action);
    }

    QLineEdit *query_;
    QListWidget *results_;
    QLabel *empty_;
    std::vector<Tool> tools_;
    std::vector<workbench::Named> named_;
    std::vector<size_t> found_;
    ControlNames labels_;
};

void add_finder(Editor &editor) {
    const auto open = [&editor] {
        Inside &in = inside(editor);
        if (!in.finder) in.finder = new Finder(editor);
        in.finder->begin();
    };
    editor.add_action("Tools", "find_tool", "&Find a tool…", QKeySequence("Ctrl+K"), open);
    if (auto *bar = editor.window()->findChild<QMenuBar *>()) {
        auto *button = new QToolButton;
        button->setObjectName("toolFinderOpen");
        button->setText("Find a tool  " + QKeySequence("Ctrl+K").toString(QKeySequence::NativeText));
        button->setAutoRaise(true);
        QObject::connect(button, &QToolButton::clicked, &editor, open);
        bar->setCornerWidget(button);
    }
}

}  // namespace desktop
}  // namespace kerfkite
