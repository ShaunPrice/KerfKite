// The objects in the order they are cut.
#include <QListWidget>
#include <algorithm>

#include "../core/layers.hpp"
#include "drawing.hpp"

namespace kerfkite {
namespace desktop {

namespace {

class Objects : public QWidget {
public:
    explicit Objects(Editor &editor) : editor_(editor), list_(new QListWidget) {
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 4, 4, 4);
        list_->setObjectName("objects");
        list_->setAccessibleName("Objects, in cutting order");
        list_->setMinimumHeight(240);
        list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
        column->addWidget(list_, 1);
        connect(list_, &QListWidget::itemSelectionChanged, &editor, [this] {
            if (showing_) return;
            std::vector<size_t> chosen;
            for (int i = 0; i < list_->count(); ++i)
                if (list_->item(i)->isSelected() && i != list_->currentRow()) chosen.push_back(static_cast<size_t>(i));
            // The one just clicked has the handles.
            if (list_->currentItem() && list_->currentItem()->isSelected()) chosen.push_back(static_cast<size_t>(list_->currentRow()));
            editor_.select(chosen);
        });
        connect(list_, &QListWidget::itemDoubleClicked, &editor, [this] { editor_.show_section("Object properties"); });
        auto *grid = new QGridLayout;
        column->addLayout(grid);
        grid->addWidget(earlier_ = push("earlier", "Cut earlier", &editor, [this] { reorder(-1); }), 0, 0);
        grid->addWidget(later_ = push("later", "Cut later", &editor, [this] { reorder(1); }), 0, 1);
        grid->addWidget(toggle_ = push("toggleOutput", "Enable / disable output", &editor, [this] { toggle(); }), 1, 0);
        grid->addWidget(remove_ = push("remove", "Delete selected", &editor, [this] { remove(); }), 1, 1);
        column->addWidget(hint("Object order determines cut order within a layer. Double-click an object to see its properties."));
        editor.add_action("Edit", "delete", "&Delete", QKeySequence::Delete, [this] { remove(); });
        connect(&editor, &Editor::changed, this, [this] { list(); });
        connect(&editor, &Editor::selection_changed, this, [this] { show(); });
    }

private:
    void reorder(int by) {
        const int index = editor_.selected(), target = index + by;
        if (index < 0 || target < 0 || target >= static_cast<int>(editor_.document().objects().size())) return;
        editor_.act([&] {
            editor_.document().reorder(static_cast<size_t>(index), by);
            editor_.select({static_cast<size_t>(target)});
        });
    }
    void toggle() {
        if (editor_.selected() < 0) return;
        const bool on = !bool_of(editor_.document().objects().at(static_cast<size_t>(editor_.selected())), "output", true);
        const bool done = editor_.act([&] {
            editor_.document().edit([&](Document::Parts &parts) {
                for (const size_t index : editor_.selection()) parts.objects.at(index)["output"] = on;
            });
        });
        if (done) editor_.say(on ? "Selected object enabled" : "Selected object excluded from output");
    }
    void remove() {
        if (editor_.selection().empty()) return;
        editor_.act([&] {
            const std::vector<size_t> chosen = editor_.selection();
            editor_.document().edit([&](Document::Parts &parts) {
                Json next = Json::array();
                for (size_t i = 0; i < parts.objects.size(); ++i)
                    if (std::find(chosen.begin(), chosen.end(), i) == chosen.end()) next.push_back(parts.objects.at(i));
                parts.objects = std::move(next);
            });
            editor_.select({});
        });
    }
    void list() {
        showing_ = true;
        const Json &objects = editor_.document().objects(), rows = editor_.document().layers();
        list_->clear();
        for (size_t i = 0; i < objects.size(); ++i) {
            const Json &object = objects.at(i), &layer = layer_of(object, rows), *own = member(object, "operationSettings");
            QString words = QString("%1. ").arg(i + 1) + (bool_of(object, "output", true) ? "" : "[OFF] ") + text(string_of(object, "name"));
            if (own && !string_of(*own, "operation").empty()) words += " · " + text(string_of(*own, "operation"));
            QPixmap colour(6, 16);
            colour.fill(QColor(text(string_of(layer, "color"))));
            auto *item = new QListWidgetItem(QIcon(colour), words, list_);
            item->setToolTip(text(string_of(layer, "name")) + (bool_of(layer, "visible") ? "" : " · hidden") +
                             (bool_of(layer, "output") ? "" : " · output off"));
        }
        showing_ = false;
    }
    void show() {
        showing_ = true;
        const std::vector<size_t> chosen = editor_.selection();
        for (int i = 0; i < list_->count(); ++i) list_->item(i)->setSelected(std::find(chosen.begin(), chosen.end(), static_cast<size_t>(i)) != chosen.end());
        if (editor_.selected() >= 0) list_->setCurrentRow(editor_.selected(), QItemSelectionModel::NoUpdate);
        for (QPushButton *button : {earlier_, later_, toggle_, remove_}) button->setEnabled(editor_.selected() >= 0);
        showing_ = false;
    }

    Editor &editor_;
    QListWidget *list_;
    QPushButton *earlier_, *later_, *toggle_, *remove_;
    bool showing_ = false;
};

}  // namespace

void add_objects(Editor &editor) { editor.add_section(Tab::Objects, "Objects", new Objects(editor)); }

}  // namespace desktop
}  // namespace kerfkite
