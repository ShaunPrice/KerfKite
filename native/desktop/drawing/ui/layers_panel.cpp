// The design layers: which are seen, which are cut and in what order, what they are cut with, and what lies on them.
#include <QColorDialog>
#include <QHeaderView>
#include <QLineEdit>
#include <QTreeWidget>
#include <QUuid>

#include "../core/layers.hpp"
#include "drawing.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

QIcon swatch(const QString &color) {
    QPixmap picture(14, 14);
    picture.fill(QColor(color));
    return QIcon(picture);
}

class Layers : public QWidget {
public:
    explicit Layers(Editor &editor) : editor_(editor) {
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 4, 4, 4);
        column->addWidget(hint(
            "Layer order is cutting order. Hidden artwork still cuts if Output is on. Object CAM overrides layer settings; layer settings override global CAM. "
            "Machine, work area and stock settings stay global. New artwork goes on the chosen layer."));
        list_ = new QTreeWidget;
        list_->setObjectName("designLayerList");
        list_->setAccessibleName("Layers, in cutting order");
        list_->setRootIsDecorated(false);
        list_->setHeaderLabels({"Layer", "Visible", "Output"});
        list_->header()->setStretchLastSection(false);
        list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        for (const int each : {1, 2}) list_->header()->setSectionResizeMode(each, QHeaderView::ResizeToContents);
        list_->setMinimumHeight(160);
        column->addWidget(list_);
        auto *order = new QHBoxLayout;
        column->addLayout(order);
        order->addWidget(earlier_ = push("designLayerEarlier", "Cut earlier", &editor, [this] { reorder(-1); }));
        order->addWidget(later_ = push("designLayerLater", "Cut later", &editor, [this] { reorder(1); }));

        earlier_->setAccessibleName("Cut layer earlier");
        later_->setAccessibleName("Cut layer later");

        auto *fields = new FieldGrid;
        column->addLayout(fields);
        name_ = fields->add("Layer name", new QLineEdit("New layer"));
        name_->setObjectName("designLayerName");
        name_->setMaxLength(80);
        color_ = fields->add("Colour", new QLineEdit("#c77829"));
        color_->setObjectName("designLayerColor");
        color_->setMaxLength(7);
        QAction *choose = color_->addAction(swatch("#c77829"), QLineEdit::TrailingPosition);
        choose->setToolTip("Choose a colour");
        connect(color_, &QLineEdit::textChanged, choose, [choose](const QString &now) { choose->setIcon(swatch(now)); });
        connect(choose, &QAction::triggered, this, [this] {
            const QColor chosen = QColorDialog::getColor(QColor(color_->text()), this, "Layer colour");
            if (chosen.isValid()) color_->setText(chosen.name());
        });
        auto *grid = new QGridLayout;
        column->addLayout(grid);
        const struct {
            const char *name, *label;
            void (Layers::*run)();
            int row, place, span;
        } buttons[] = {{"designLayerCreate", "Create layer", &Layers::create, 0, 0, 1},
                       {"designLayerRename", "Apply name / colour", &Layers::rename, 0, 1, 1},
                       {"designLayerAssign", "Assign selected objects", &Layers::assign, 1, 0, 2},
                       {"designLayerCapture", "Use current CAM for layer", &Layers::capture, 2, 0, 2},
                       {"designLayerClear", "Use global CAM for layer", &Layers::release, 3, 0, 2},
                       {"designLayerDelete", "Delete layer → Default", &Layers::remove, 4, 0, 2}};
        for (const auto &each : buttons)
            grid->addWidget(push(each.name, each.label, &editor, [this, run = each.run] { editor_.act([&] { (this->*run)(); }); }), each.row, each.place, 1,
                            each.span);
        column->addWidget(status_ = hint(""));
        status_->setObjectName("designLayerStatus");
        connect(list_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *now) {
            if (showing_ || !now) return;
            editor_.document().set_active_layer(text(now->data(0, Qt::UserRole).toString()));
            describe();
        });
        connect(list_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int part) {
            if (showing_ || part < 1) return;
            const std::string id = text(item->data(0, Qt::UserRole).toString());
            const bool on = item->checkState(part) == Qt::Checked;
            // Not from within the list's own signal: the change fills the list again.
            QMetaObject::invokeMethod(
                this, [this, id, part, on] { editor_.act([&] { update(id, part == 1 ? "visible" : "output", Json(on)); }); }, Qt::QueuedConnection);
        });
        connect(&editor, &Editor::changed, this, [this] { show(); });
    }

private:
    Document &document() const { return editor_.document(); }
    void commit(const Json &rows, const std::function<void(Json &objects)> &more = nullptr) {
        const Json valid = checked_layers(rows);
        document().edit([&](Document::Parts &parts) {
            if (more) more(parts.objects);
            parts.extras["designLayers"] = valid;
        });
    }
    void update(const std::string &id, const char *name, Json value) {
        Json rows = document().layers();
        rows.at(layer_index(rows, id))[name] = std::move(value);
        commit(rows);
    }
    void create() {
        Json rows = document().layers(), row = Json::object();
        const std::string id = "layer_" + text(QUuid::createUuid().toString(QUuid::Id128));
        row["id"] = id;
        row["name"] = text(name_->text());
        row["color"] = text(color_->text());
        row["visible"] = true;
        row["output"] = true;
        row["settings"] = Json::object();
        rows.push_back(std::move(row));
        commit(rows);
        document().set_active_layer(id);
    }
    void rename() {
        Json rows = document().layers();
        Json &row = rows.at(layer_index(rows, document().active_layer()));
        row["name"] = text(name_->text());
        row["color"] = text(color_->text());
        commit(rows);
    }
    void assign() {
        if (editor_.selection().empty()) throw ValueError("Select an object first.");
        commit(document().layers(), [this](Json &objects) {
            for (const size_t index : editor_.selection()) objects.at(index)["designLayerId"] = document().active_layer();
        });
    }
    void capture() { update(document().active_layer(), "settings", captured_settings(document().settings())); }
    void release() {
        const Json rows = document().layers(), &settings = rows.at(layer_index(rows, document().active_layer())).at("settings"),
                   *tabs = member(settings, "tabs");
        if (tabs && !tabs->is_null() && *tabs != Json(false))
            throw ValueError("Layer contains holding tabs. Reapply CAM with explicit tab settings before removing its settings.");
        update(document().active_layer(), "settings", Json::object());
    }
    void remove() {
        const std::string id = document().active_layer();
        if (id == "default") throw ValueError("Keep the Default layer; rename it if needed.");
        if (!editor_.ask_yes(
                "Delete this layer and move its objects to Default? They will use Default layer visibility, output and shared CAM settings; object overrides stay."))
            return;
        Json rows = Json::array();
        for (const Json &row : document().layers())
            if (row.at("id") != Json(id)) rows.push_back(row);
        commit(rows, [&](Json &objects) {
            for (Json &object : objects)
                if (const Json *layer = member(object, "designLayerId"); layer && *layer == Json(id)) object["designLayerId"] = "default";
        });
        document().set_active_layer("default");
    }
    void reorder(int by) {
        Json rows = document().layers();
        const size_t from = layer_index(rows, document().active_layer());
        const long long to = static_cast<long long>(from) + by;
        if (to < 0 || to >= static_cast<long long>(rows.size())) return;
        rows.at(from).swap(rows.at(static_cast<size_t>(to)));
        editor_.act([&] { commit(rows); });
    }

    void show() {
        showing_ = true;
        const Json rows = document().layers();
        const std::string active = document().active_layer();
        list_->clear();
        for (const Json &row : rows) {
            auto *item = new QTreeWidgetItem(list_, {text(string_of(row, "name"))});
            item->setIcon(0, swatch(text(string_of(row, "color"))));
            item->setData(0, Qt::UserRole, text(string_of(row, "id")));
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            item->setCheckState(1, bool_of(row, "visible") ? Qt::Checked : Qt::Unchecked);
            item->setCheckState(2, bool_of(row, "output") ? Qt::Checked : Qt::Unchecked);
            if (string_of(row, "id") == active) list_->setCurrentItem(item);
        }
        showing_ = false;
        describe();
    }
    void describe() {
        const Json rows = document().layers();
        const size_t index = layer_index(rows, document().active_layer());
        name_->setText(text(string_of(rows.at(index), "name")));
        color_->setText(text(string_of(rows.at(index), "color")));
        earlier_->setEnabled(index > 0);
        later_->setEnabled(index + 1 < rows.size());
        status_->setText(rows.at(index).at("settings").empty() ? "Layer uses global CAM settings."
                                                               : "Layer has shared CAM settings. Explicit object overrides take priority.");
    }

    Editor &editor_;
    QTreeWidget *list_;
    QLineEdit *name_, *color_;
    QLabel *status_;
    QPushButton *earlier_, *later_;
    bool showing_ = false;
};

}  // namespace

void add_layers(Editor &editor) { editor.add_section(Tab::Layers, "Layers and cutting order", new Layers(editor)); }

}  // namespace desktop
}  // namespace kerfkite
