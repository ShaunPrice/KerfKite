#include <QBoxLayout>
#include <QFormLayout>
#include <QInputDialog>
#include <QListWidget>
#include <algorithm>

#include "../../canvas.hpp"
#include "../../editor.hpp"
#include "../../form.hpp"

namespace kerfkite {
namespace desktop {

namespace {

QWidget *shapes(Editor &editor) {
    auto *panel = new QWidget;
    auto *row = new QHBoxLayout(panel);
    // A new shape is laid clear of the one before it.
    const auto place = [&editor](auto &&add) {
        editor.act([&] {
            const double at = 10 + 5.0 * static_cast<double>(editor.document().objects().size() % 10);
            editor.select({add(at)});
        });
    };
    row->addWidget(push("rectangle", "Rectangle", &editor, [&editor, place] { place([&](double at) { return editor.document().add_rectangle(at, at, 60, 40); }); }));
    row->addWidget(push("ellipse", "Ellipse", &editor, [&editor, place] { place([&](double at) { return editor.document().add_ellipse(at, at, 50, 50); }); }));
    row->addWidget(push("polygon", "Polygon", &editor, [&editor, place] {
        bool chosen = false;
        const int sides = QInputDialog::getInt(editor.window(), "Polygon", "Number of sides", 6, 3, 64, 1, &chosen);
        if (chosen) place([&](double at) { return editor.document().add_polygon(at, at, 50, sides); });
    }));
    return panel;
}

class Objects : public QWidget {
public:
    explicit Objects(Editor &editor) : editor_(editor), list_(new QListWidget) {
        auto *column = new QVBoxLayout(this);
        list_->setObjectName("objects");
        list_->setAccessibleName("Objects, in cutting order");
        list_->setMinimumHeight(180);
        list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
        column->addWidget(list_);
        QObject::connect(list_, &QListWidget::itemSelectionChanged, &editor, [this] {
            if (showing_) return;
            std::vector<size_t> chosen;
            for (int i = 0; i < list_->count(); ++i)
                if (list_->item(i)->isSelected()) chosen.push_back(static_cast<size_t>(i));
            editor_.select(chosen);
        });
        auto *order = new QHBoxLayout;
        column->addLayout(order);
        const auto reorder = [this](int by) {
            const int index = editor_.selected(), target = index + by;
            if (index < 0 || target < 0 || target >= static_cast<int>(editor_.document().objects().size())) return;
            editor_.act([&] {
                editor_.document().reorder(static_cast<size_t>(index), by);
                editor_.select({static_cast<size_t>(target)});
            });
        };
        order->addWidget(earlier_ = push("earlier", "Cut earlier", &editor, [reorder] { reorder(-1); }));
        order->addWidget(later_ = push("later", "Cut later", &editor, [reorder] { reorder(1); }));
        order->addWidget(remove_ = push("remove", "Delete", &editor, [this] { remove(); }));
        editor.add_action("Edit", "delete", "&Delete", QKeySequence::Delete, [this] { remove(); });
        auto *form = new QFormLayout;
        column->addLayout(form);
        for (const auto &[name, label] : {std::pair{"object_x", "X"}, {"object_y", "Y"}, {"object_w", "Width"}, {"object_h", "Height"}}) {
            const bool place = name[7] == 'x' || name[7] == 'y';
            QDoubleSpinBox *box = number_field(name, place ? -2000 : 0.001, 2000, place ? 0 : 1, 3, 1, "mm");
            form->addRow(label, box);
            size_.push_back(box);
            QObject::connect(box, &QDoubleSpinBox::valueChanged, &editor, [this] {
                const int index = editor_.selected();
                if (showing_ || index < 0) return;
                const double x = size_[0]->value(), y = size_[1]->value();
                editor_.act([&] { editor_.document().place(static_cast<size_t>(index), {x, y, x + size_[2]->value(), y + size_[3]->value()}); });
            });
        }
        output_ = new QCheckBox("Machine this object");
        form->addRow(output_);
        QObject::connect(output_, &QCheckBox::clicked, &editor, [this](bool on) {
            const int index = editor_.selected();
            if (index >= 0) editor_.act([&] { editor_.document().set_output(static_cast<size_t>(index), on); });
        });
        QObject::connect(&editor, &Editor::changed, this, [this] { list(); });
        QObject::connect(&editor, &Editor::selection_changed, this, [this] { show(); });
    }

private:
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
        const Document &document = editor_.document();
        list_->clear();
        for (size_t i = 0; i < document.objects().size(); ++i)
            list_->addItem(QString("%1. ").arg(i + 1) + text(document.objects().at(i).at("name").get<std::string>()) + (document.output(i) ? "" : "  (not machined)"));
        showing_ = false;
    }
    void show() {
        showing_ = true;
        const int index = editor_.selected();
        const std::vector<size_t> chosen = editor_.selection();
        for (int i = 0; i < list_->count(); ++i) list_->item(i)->setSelected(std::find(chosen.begin(), chosen.end(), static_cast<size_t>(i)) != chosen.end());
        const bool any = index >= 0;
        if (any) {
            const Box box = editor_.document().bounds(static_cast<size_t>(index));
            const double values[] = {box[0], box[1], box[2] - box[0], box[3] - box[1]};
            for (size_t i = 0; i < 4; ++i) size_[i]->setValue(values[i]);
            output_->setChecked(editor_.document().output(static_cast<size_t>(index)));
        }
        for (QDoubleSpinBox *box : size_) box->setEnabled(any);
        output_->setEnabled(any);
        for (QPushButton *button : {earlier_, later_, remove_}) button->setEnabled(any);
        showing_ = false;
    }

    Editor &editor_;
    QListWidget *list_;
    QPushButton *earlier_, *later_, *remove_;
    std::vector<QDoubleSpinBox *> size_;
    QCheckBox *output_;
    bool showing_ = false;
};

}  // namespace

void add_drawing(Editor &editor) {
    editor.add_section(Tab::Design, "Shapes", shapes(editor));
    editor.add_section(Tab::Objects, "Objects", new Objects(editor));
}

}  // namespace desktop
}  // namespace kerfkite
