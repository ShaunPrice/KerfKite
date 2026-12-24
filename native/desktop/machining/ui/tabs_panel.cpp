// Holding tabs: their size and number, and their places put on the cutter's own contour on the drawing.
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <algorithm>
#include <cmath>

#include "../../canvas.hpp"
#include "../core/settings.hpp"
#include "../core/tabs.hpp"
#include "kerfkite/errors.hpp"
#include "panels.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

namespace {

constexpr double kReach = 12;  // pixels from the contour or a tab

class TabsPanel : public QWidget, private CanvasTool {
public:
    explicit TabsPanel(Editor &editor) : editor_(editor) {
        auto *column = new QVBoxLayout(this);
        column->addWidget(
            small_print("These draft settings apply to the selected operation only when you choose Assign. Stock thickness also updates the project default on "
                        "assignment."));
        QFormLayout *form = narrow_form();
        column->addLayout(form);
        const auto add = [form](Number *field, const char *label) {
            form->addRow(row_label(QString(label)), field);
            return field;
        };
        thickness_ = add(new Number("tabStockThickness", "Stock thickness for selected operation", .01, 50, 10), "Stock thickness \xc2\xb7 mm");
        width_ = add(new Number("tabWidth", "Nominal tab width along contour", .01, 100, 5, .1), "Tab width along contour \xc2\xb7 mm");
        height_ = add(new Number("tabHeight", "Tab height above stock bottom", .01, 50, 2, .1), "Tab height above stock bottom \xc2\xb7 mm");
        placement_ = narrow_choice("tabPlacement", "Placement", {{"count", "Evenly spaced"}, {"positions", "Explicit contour positions"}});
        form->addRow(row_label("Placement"), placement_);
        count_ = new Number("tabCount", "Tabs per closed contour", 1, 100, 4, 1, true);
        form->addRow(count_row_ = labelled(row_label("Tabs per closed contour"), count_));
        positions_ = line_field("tabPositions", "Positions, % around contour, separated by commas", "12.5,37.5,62.5,87.5", 4000);
        positions_->setPlaceholderText("0 to less than 100");
        form->addRow(positions_row_ = labelled(row_label(QString("Positions \xc2\xb7 % around contour, separated by commas")), positions_));
        QObject::connect(placement_, &QComboBox::currentIndexChanged, this, [this] { show_placement(); });
        show_placement();

        column->addWidget(push("loadHoldingTabs", "Load assigned tab settings", &editor, [this] { load(); }));
        column->addWidget(push("placeTabs", "Place tabs on cutter contour", &editor, [this] { start(); }));
        column->addWidget(placing_ = placing_group());
        column->addWidget(push("assignHoldingTabs", "Assign tabs and settings to selected", &editor, [this] {
            const Json draft = this->draft();
            if (change_chosen(editor_, [&](Json &object, Json &settings) { assign_tabs(object, settings, draft); }))
                editor_.say(
                    "Holding tabs assigned to the selected object. Generate a new preview; placement overlaps and cutter-path geometry are validated during "
                    "CAM.");
        }));
        column->addWidget(push("removeHoldingTabs", "Remove tabs from selected object", &editor, [this] {
            if (change_chosen(editor_, [](Json &object, Json &) { remove_tabs(object); }))
                editor_.say("Holding tabs removed from selected object. Generate a new preview before running.");
        }));
        column->addWidget(
            small_print("Set stock thickness and a cut depth reaching its bottom. Flat end mill only; closed line/inside/outside contours. Tabs are positioned "
                        "on the compensated path. "
                        "One cutter diameter of plateau padding is added. Inspect corners and nearby cuts; tabs do not replace clamping. Generate a fresh "
                        "preview to inspect retained "
                        "tab height."));
        const auto stock = [this] { thickness_->show_value(stock_ = editor_.document().number("stock_thickness")); };
        QObject::connect(&editor, &Editor::document_replaced, this, stock);
        // A thickness changed since, on the CAM tab or by undo, is the one the tabs are for.
        QObject::connect(&editor, &Editor::changed, this, [this, stock] {
            if (editor_.document().number("stock_thickness") != stock_) stock();
        });
        const auto left_behind = [this] {
            if (contours_.empty() || signature() == before_) return;
            finish();
            editor_.say("Selection changed. Open tab placement again.", true);
        };
        QObject::connect(&editor, &Editor::changed, this, left_behind);
        QObject::connect(&editor, &Editor::selection_changed, this, left_behind);
        editor.canvas().installEventFilter(this);
    }

private:
    // While tabs are placed, Delete takes a tab away and not the object.
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() == QEvent::ShortcutOverride && !contours_.empty() && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Delete) {
            event->accept();
            return true;
        }
        return QWidget::eventFilter(watched, event);
    }

    struct Contour {
        Stations stations;
        QPolygonF line;
        Box box;
    };

    QWidget *placing_group() {
        auto *group = new QFrame;
        group->setObjectName("tab-map");
        group->setFrameShape(QFrame::StyledPanel);
        auto *column = new QVBoxLayout(group);
        column->addWidget(
            small_print("Click the contour on the drawing to add a tab. Drag a marker to move it. Each percentage applies to every contour on this object."));
        QFormLayout *form = narrow_form();
        column->addLayout(form);
        outline_ = narrow_choice("tab-outline", "Cutter contour", {});
        form->addRow(row_label("Cutter contour"), outline_);
        station_ = new Number("tab-station", "Selected tab, % from contour start", 0, 99.99999, 0, .1);
        form->addRow(row_label(QString("Selected tab \xc2\xb7 % from contour start")), station_);
        column->addWidget(info_ = small_print(""));
        info_->setObjectName("tab-map-info");
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        row->addWidget(remove_ = push("tab-delete", "Remove tab", this, [this] { remove(); }));
        row->addWidget(keep_ = push("tab-keep", "Use positions", this, [this] { keep(); }));
        row->addWidget(push("tab-cancel", "Cancel", this, [this] { finish(); }));
        QObject::connect(outline_, &QComboBox::currentIndexChanged, this, [this] { editor_.canvas().update(); });
        QObject::connect(station_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
            if (showing_ || chosen_ < 0) return;
            places_[static_cast<size_t>(chosen_)] = value / 100;
            show_places();
        });
        group->hide();
        return group;
    }

    void show_placement() {
        const bool explicit_places = placement_->currentData().toString() == "positions";
        count_row_->setVisible(!explicit_places);
        positions_row_->setVisible(explicit_places);
    }
    Json draft() const {
        Json out = Json::object();
        out["thickness"] = as_json(thickness_->value());
        out["width"] = as_json(width_->value());
        out["height"] = as_json(height_->value());
        out["placement"] = text(placement_->currentData().toString());
        out["count"] = as_json(count_->value());
        out["positions"] = text(positions_->text());
        return out;
    }
    const Json &object() const {
        if (editor_.selected() < 0) throw ValueError("Select an object");
        return editor_.document().objects().at(static_cast<size_t>(editor_.selected()));
    }
    void load() {
        attempt(editor_, [&] {
            const Json draft = tab_draft(object(), editor_.document().settings());
            width_->show_value(number_of(draft, "width"));
            height_->show_value(number_of(draft, "height"));
            thickness_->show_value(number_of(draft, "thickness"));
            placement_->setCurrentIndex(placement_->findData(text(string_of(draft, "placement"))));
            if (draft.contains("positions")) positions_->setText(text(string_of(draft, "positions")));
            if (draft.contains("count")) count_->show_value(number_of(draft, "count"));
        });
    }

    // What the contours were made from.
    Json signature() const {
        Json out = Json::array();
        const int index = editor_.selected();
        if (index < 0 || index >= static_cast<int>(editor_.document().objects().size())) return out;
        out.push_back(editor_.document().objects().at(static_cast<size_t>(index)).at("paths"));
        for (const char *name : {"mode", "operation", "tool_diameter", "width", "height"}) out.push_back(editor_.document().setting(name));
        return out;
    }
    void start() {
        attempt(editor_, [&] {
            Json request = tab_outline_request(object(), editor_.document().settings());
            const std::vector<double> places =
                placement_->currentData().toString() == "count" ? even_positions(count_->value()) : read_positions(text(positions_->text()));
            finish();
            const Json before = signature();
            editor_.workstation().ask("POST", "/api/generate", std::move(request), [this, before, places](const Json &answer) {
                attempt(editor_, [&] {
                    if (answer.contains("error")) throw ValueError(string_of(answer, "error"));
                    if (before != signature()) throw ValueError("Selection changed. Open tab placement again.");
                    std::vector<Contour> contours;
                    for (const Json &path : answer.at("prepared_paths")) {
                        Contour contour{stations(path), {}, {1e9, 1e9, -1e9, -1e9}};
                        for (const Json &p : path) {
                            const double x = p.at(0).get<double>(), y = p.at(1).get<double>();
                            contour.line << QPointF(x, y);
                            contour.box = {std::min(contour.box[0], x), std::min(contour.box[1], y), std::max(contour.box[2], x), std::max(contour.box[3], y)};
                        }
                        contours.push_back(std::move(contour));
                    }
                    if (contours.empty()) throw ValueError("The operation produced no closed contours.");
                    before_ = before;
                    places_ = places;
                    chosen_ = 0;
                    dragging_ = false;
                    outline_->clear();
                    Box all = contours[0].box;
                    for (size_t i = 0; i < contours.size(); ++i) {
                        const Box &box = contours[i].box;
                        all = {std::min(all[0], box[0]), std::min(all[1], box[1]), std::max(all[2], box[2]), std::max(all[3], box[3])};
                        outline_->addItem(QString("Contour %1 \xc2\xb7 %2 mm").arg(i + 1).arg(text(fixed(contours[i].stations.length, 2))));
                    }
                    contours_ = std::move(contours);
                    editor_.canvas().fit_box(all);
                    editor_.canvas().set_tool(this);
                    editor_.canvas().setFocus();
                    placing_->show();
                    show_places();
                    editor_.say("Click the cutter contour to add a tab, or drag a marker.");
                });
            });
        });
    }
    void show_places() {
        showing_ = true;
        station_->setEnabled(chosen_ >= 0);
        remove_->setEnabled(chosen_ >= 0);
        keep_->setEnabled(!places_.empty());
        if (chosen_ >= 0) station_->setValue(to_places(places_[static_cast<size_t>(chosen_)] * 100, 5));
        showing_ = false;
        const size_t which = static_cast<size_t>(std::max(0, outline_->currentIndex()));
        if (which < contours_.size())
            set_words(info_, QString("%1 tabs \xc2\xb7 cutter contour %2 mm").arg(places_.size()).arg(text(fixed(contours_[which].stations.length, 2))));
        editor_.canvas().update();
    }
    void remove() {
        if (chosen_ < 0) return;
        dragging_ = false;  // its marker may be held just now
        places_.erase(places_.begin() + chosen_);
        chosen_ = std::min(chosen_, static_cast<int>(places_.size()) - 1);
        show_places();
    }
    void keep() {
        attempt(editor_, [&] {
            if (signature() != before_) throw ValueError("Selection changed. Reopen tab placement.");
            if (places_.empty()) return;
            placement_->setCurrentIndex(placement_->findData("positions"));
            positions_->setText(text(write_positions(places_)));
            finish();
            editor_.say("Positions copied. Assign the tabs to apply these settings to the selected object.");
        });
    }
    void finish() {
        if (editor_.canvas().tool() == this)
            editor_.canvas().set_tool(nullptr);
        else
            ended();
    }

    // ---- on the drawing
    QPointF on_screen(const Contour &contour, double fraction) const {
        const auto at = at_station(contour.stations, fraction);
        return editor_.canvas().to_screen(at[0], at[1]);
    }
    bool press(Canvas &canvas, QPointF at, QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton) return false;
        double nearest = kReach;
        int contour = -1, place = -1;
        for (size_t c = 0; c < contours_.size(); ++c)
            for (size_t i = 0; i < places_.size(); ++i) {
                const QPointF away = on_screen(contours_[c], places_[i]) - event->position();
                const double gap = std::hypot(away.x(), away.y());
                if (gap >= nearest) continue;
                nearest = gap;
                contour = static_cast<int>(c);
                place = static_cast<int>(i);
            }
        if (place < 0) {
            Station best;
            nearest = kReach / canvas.scale();
            for (size_t c = 0; c < contours_.size(); ++c) {
                const Station found = nearest_station(contours_[c].stations, at.x(), at.y());
                if (found.distance > nearest) continue;
                nearest = found.distance;
                best = found;
                contour = static_cast<int>(c);
            }
            if (contour < 0 || places_.size() >= 100) return true;  // the choice of an object is left as it is
            place = static_cast<int>(places_.size());
            places_.push_back(best.fraction);
        }
        chosen_ = place;
        dragging_ = true;
        outline_->setCurrentIndex(contour);
        show_places();
        return true;
    }
    bool move(Canvas &, QPointF at, QMouseEvent *) override {
        if (!dragging_) return false;
        places_[static_cast<size_t>(chosen_)] = nearest_station(contours_[static_cast<size_t>(outline_->currentIndex())].stations, at.x(), at.y()).fraction;
        show_places();
        return true;
    }
    bool release(Canvas &, QPointF, QMouseEvent *) override {
        const bool was = dragging_;
        dragging_ = false;
        return was;
    }
    bool double_click(Canvas &, QPointF, QMouseEvent *) override { return true; }
    bool key(Canvas &, QKeyEvent *event) override {
        if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace)
            remove();
        else if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
            keep();
        else if (event->key() == Qt::Key_Escape) {
            finish();
            event->ignore();  // for the window too, where Escape stops a running job
        } else
            return false;
        return true;
    }
    void paint(QPainter &painter, const Canvas &canvas) override {
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        for (size_t c = 0; c < contours_.size(); ++c) {
            const bool current = static_cast<int>(c) == outline_->currentIndex();
            QPolygonF line;
            for (const QPointF &p : contours_[c].line) line << canvas.to_screen(p.x(), p.y());
            painter.setPen(QPen(QColor("#285665"), current ? 3 : 1.5));
            painter.setBrush(Qt::NoBrush);
            painter.drawPolyline(line);
            painter.setPen(QPen(Qt::white, 1.5));
            for (size_t i = 0; i < places_.size(); ++i) {
                painter.setBrush(static_cast<int>(i) == chosen_ ? QColor("#b74f11") : QColor("#227c68"));
                painter.drawEllipse(on_screen(contours_[c], places_[i]), current ? 7 : 5, current ? 7 : 5);
            }
        }
        painter.restore();
    }
    void ended() override {
        contours_.clear();
        dragging_ = false;
        placing_->hide();
    }

    Editor &editor_;
    Number *thickness_, *width_, *height_, *count_, *station_;
    QComboBox *placement_, *outline_;
    QLineEdit *positions_;
    QWidget *placing_, *count_row_, *positions_row_;
    QLabel *info_;
    QPushButton *remove_, *keep_;
    std::vector<Contour> contours_;
    std::vector<double> places_;
    double stock_ = 0;
    int chosen_ = -1;
    bool dragging_ = false, showing_ = false;
    Json before_;
};

}  // namespace

QWidget *tabs_panel(Editor &editor) { return new TabsPanel(editor); }

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
