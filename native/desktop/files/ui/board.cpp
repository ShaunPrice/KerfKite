// Circuit boards: a copper layer, a board outline and a drill file become reviewed layers of the design, one for each
// tool. Nothing here talks to a machine. See docs/PCB.md.
#include <QBoxLayout>
#include <QFileDialog>
#include <QFileInfo>
#include <QHelpEvent>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <algorithm>
#include <cmath>

#include "../../canvas.hpp"
#include "../../form.hpp"
#include "../../side_panel.hpp"
#include "../core/interchange.hpp"
#include "../core/pcb_board.hpp"
#include "../core/script_text.hpp"
#include "common.hpp"
#include "design_extra.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

namespace {

const Json kNone = Json::array();
const char *kBoardFiles[] = {"copper", "outline", "drill"};

QString bullets(const std::vector<std::string> &lines) {
    QStringList out;
    for (const std::string &line : lines) out << "\xE2\x80\xA2 " + text(line);
    return out.join('\n');
}

QString counted(size_t count, const char *one, const char *more) { return QString::number(count) + (count == 1 ? one : more); }

class Board : public QWidget {
public:
    explicit Board(Editor &editor) : editor_(editor), background_(this) {
        auto *column = new QVBoxLayout(this);
        column->addWidget(hint("Engrave a board from the files a design program exports for manufacture. Review shows what was read and every warning; Add to design makes one layer for "
                               "each tool, with Output off. Importing sends nothing to a machine."));
        auto *form = new_form();
        column->addLayout(form);
        const char *labels[] = {"Copper layer \xC2\xB7 Gerber", "Board outline \xC2\xB7 Gerber", "Drill file \xC2\xB7 Excellon"};
        for (size_t i = 0; i < 3; ++i) add_row(form, labels[i], file_row(i, labels[i]));
        add_row(form, "Side", side_ = choice_field("pcb-side", {{"top", "Top"}, {"bottom", "Underside, mirrored"}}));
        const auto number = [this](QFormLayout *to, const QString &label, const char *name, double low, double high, double value, int decimals, double step, const char *unit) {
            QDoubleSpinBox *box = number_field(name, low, high, value, decimals, step, unit);
            add_row(to, label, box);
            QObject::connect(box, &QDoubleSpinBox::valueChanged, this, [this] { edited(); });
            return box;
        };
        corner_x_ = number(form, "Board corner X", "pcb-corner-x", 0, 1000, 5, 3, .5, "mm");
        corner_y_ = number(form, "Board corner Y", "pcb-corner-y", 0, 1000, 5, 3, .5, "mm");
        register_ = check("pcb-register", "Register with the board in this design", true);
        register_->setToolTip("The other side of a board is placed as the first was, and mirrored about the middle of the same outline.");
        column->addWidget(register_);

        auto *tool = new QWidget;
        auto *tools = new_form(tool);
        tools->setContentsMargins(0, 4, 0, 4);
        add_row(tools, "Tool", kind_ = choice_field("pcb-kind", {{"v", "V-bit"}, {"width", "Width of cut stated"}}));
        tip_ = number(tools, "Tip width", "pcb-tip", 0, 10, .1, 3, .01, "mm");
        angle_ = number(tools, "Included angle", "pcb-angle", 10, 170, 30, 1, 1, "\xC2\xB0");
        depth_ = number(tools, "Engraving depth", "pcb-depth", .01, 10, .1, 3, .01, "mm");
        width_ = number(tools, "Width of cut", "pcb-width", .01, 10, .2, 5, .01, "mm");
        passes_ = number(tools, "Passes", "pcb-passes", 1, 50, 1, 0, 1, "");
        overlap_ = number(tools, "Overlap", "pcb-overlap", 0, 90, 20, 1, 5, "%");
        add_row(tools, "Direction", direction_ = choice_field("pcb-direction", {{"climb", "Climb"}, {"conventional", "Conventional"}}));
        arc_ = number(tools, "Arc tolerance", "pcb-arc", .0005, .1, .005, 4, .001, "mm");
        tools->addRow(clip_ = check("pcb-clip", "Cut the isolation off\nat the board outline", false));
        column->addWidget(new Section("Engraving tool", tool, true));

        auto *drilling = new QWidget;
        auto *drills = new_form(drilling);
        drills->setContentsMargins(0, 4, 0, 4);
        drill_depth_ = number(drills, "Drill depth", "pcb-drill-depth", .01, 50, 1.8, 2, .1, "mm");
        cutter_ = number(drills, "Cut-out cutter", "pcb-cutter", .01, 100, 1.5, 3, .1, "mm");
        cut_depth_ = number(drills, "Cut-out depth", "pcb-cut-depth", .01, 50, 1.8, 2, .1, "mm");
        cut_step_ = number(drills, "Cut-out step down", "pcb-cut-step", .01, 10, .6, 2, .1, "mm");
        column->addWidget(new Section("Drilling and cut-out", drilling, false));

        auto *format = new QWidget;
        auto *formats = new_form(format);
        formats->setContentsMargins(0, 4, 0, 4);
        format_read_ = hint("Many drill files leave out part of their number format. After a review this shows how the file was read; state the format here if the holes land in the wrong places.");
        format_read_->setObjectName("pcb-format-read");
        formats->addRow(format_read_);
        add_row(formats, "Units", units_ = choice_field("pcb-units", {{"", "As the file states"}, {"mm", "Millimetres"}, {"inch", "Inches"}}));
        add_row(formats, "Zeros omitted", zeros_ = choice_field("pcb-zeros", {{"", "As the file states"}, {"leading", "Leading"}, {"trailing", "Trailing"}}));
        // Below their least number of digits both say that the file is to state it.
        add_row(formats, "Integer digits", integer_ = digits("pcb-integer", 0));
        add_row(formats, "Decimal digits", decimal_ = digits("pcb-decimal", -1));
        column->addWidget(format_ = new Section("Drill number format", format, false));
        format_->setObjectName("pcb-format");

        column->addWidget(push("pcb-review", "Review board", this, [this] { tried([this] { review(); }); }));
        result_ = new QWidget;
        auto *result = new QVBoxLayout(result_);
        result->setContentsMargins(0, 0, 0, 0);
        result->addWidget(summary_ = hint(""));
        summary_->setObjectName("pcb-summary");
        result->addWidget(warning_title_ = new QLabel("<b>Warnings</b>"));
        result->addWidget(warnings_ = hint(""));
        warnings_->setObjectName("pcb-warnings");
        warnings_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        result->addWidget(push("pcb-commit", "Add to design", this, [this] { commit(); }));
        column->addWidget(result_);
        show_ = new QCheckBox("Show copper and places not reached");
        show_->setObjectName("pcb-show");
        show_->setToolTip("Show the copper and the places the cutter cannot reach");
        show_->setChecked(true);
        QObject::connect(show_, &QCheckBox::toggled, this, [this] { editor_.canvas().update(); });
        column->addWidget(show_);
        status_ = new QLabel;
        status_->setObjectName("pcb-status");
        status_->setWordWrap(true);
        column->addWidget(status_);

        stages_ = new QWidget;
        auto *stages = new QVBoxLayout(stages_);
        stages->setContentsMargins(0, 0, 0, 0);
        stages->addWidget(new QLabel("<b>Board stages</b>"));
        stages->addWidget(hint("Each stage is one tool. Choose a stage, preview it, change the tool and set work Z, then run it; or turn every stage on and use Manual tool changes in CAM to "
                               "export one file for each tool."));
        stage_list_ = new QVBoxLayout;
        stages->addLayout(stage_list_);
        auto *row = new QHBoxLayout;
        stages->addLayout(row);
        row->addWidget(push("pcb-all-stages", "Output every stage", this, [this] {
            if (output([](const std::string &) { return true; })) editor_.say("Every board stage is on. Use Manual tool changes in CAM to export one file for each tool.");
        }));
        row->addWidget(push("pcb-forget", "Forget board marks", this, [this] {
            if (editor_.act([&] { editor_.document().set_extra("pcbBoards", Json()); })) editor_.say("Board marks forgotten. The layers and objects stay in the design.");
        }));
        column->addWidget(stages_);

        for (QComboBox *box : {side_, kind_, direction_, units_, zeros_}) QObject::connect(box, &QComboBox::currentIndexChanged, this, [this] { edited(); });
        QObject::connect(&editor, &Editor::changed, this, [this] { show_stages(); });
        QObject::connect(&editor, &Editor::document_replaced, this, [this] { clear(); });
        editor.canvas().add_overlay([this](QPainter &painter, const Canvas &canvas) { paint(painter, canvas); });
        editor.canvas().installEventFilter(this);
        editor.add_import("Circuit board layer or drill file", {"*.gbr", "*.ger", "*.gtl", "*.gbl", "*.gko", "*.gm1", "*.drl", "*.xln"}, [this](const QString &file) { open(file); });
        clear();
        show_width();
    }

    bool eventFilter(QObject *watched, QEvent *event) override {  // what a red ring on the drawing means
        if (event->type() == QEvent::ToolTip && watched == &editor_.canvas() && show_->isChecked()) {
            auto *help = static_cast<QHelpEvent *>(event);
            for (const Mark &mark : marks())
                if (QLineF(editor_.canvas().to_screen(mark.at.x(), mark.at.y()), help->pos()).length() <= mark.radius * editor_.canvas().scale() + 4) {
                    QToolTip::showText(help->globalPos(), mark.gap < 0 ? QString("The cutter cannot pass here") : "The cutter cannot pass here: the gap is " + QString::number(mark.gap, 'f', 3) + " mm");
                    return true;
                }
            QToolTip::hideText();
        }
        return QWidget::eventFilter(watched, event);
    }

private:
    QWidget *file_row(size_t which, const QString &label) {
        auto *holder = new QWidget;
        auto *row = new QHBoxLayout(holder);
        row->setContentsMargins(0, 0, 0, 0);
        const std::string name = std::string("pcb-") + kBoardFiles[which];
        QLineEdit *field = files_[which] = new QLineEdit;
        field->setObjectName(text(name));
        field->setAccessibleName(label);
        field->setClearButtonEnabled(true);
        field->setPlaceholderText("No file chosen");
        QObject::connect(field, &QLineEdit::textChanged, this, [this] { edited(); });
        row->addWidget(field, 1);
        row->addWidget(push((name + "-choose").c_str(), "Choose…", this, [this, field, label] {
            const QString chosen = QFileDialog::getOpenFileName(editor_.window(), label, field->text());
            if (!chosen.isEmpty()) field->setText(chosen);
        }));
        return holder;
    }
    QCheckBox *check(const char *name, const QString &label, bool on) {
        auto *box = new QCheckBox(label);
        box->setObjectName(name);
        box->setChecked(on);
        QObject::connect(box, &QCheckBox::toggled, this, [this] {
            edited();
            show_stages();
        });
        return box;
    }
    QSpinBox *digits(const char *name, int none) {
        auto *box = new QSpinBox;
        box->setObjectName(name);
        box->setRange(none, 6);
        box->setValue(none);
        box->setSpecialValueText("As the file states");
        QObject::connect(box, &QSpinBox::valueChanged, this, [this] { edited(); });
        return box;
    }
    void tried(const std::function<void()> &work) {
        try {
            work();
        } catch (const std::exception &e) {
            editor_.say(e.what(), true);
        }
    }
    static QString chosen(const QComboBox *box) { return box->currentData().toString(); }

    void show_width() {
        const bool v = chosen(kind_) == "v";
        tip_->setEnabled(v);
        angle_->setEnabled(v);
        width_->setReadOnly(v);
        width_->setButtonSymbols(v ? QAbstractSpinBox::NoButtons : QAbstractSpinBox::UpDownArrows);
        if (!v) return;
        const bool was = width_->blockSignals(true);
        width_->setValue(v_bit_width(Json(tip_->value()), Json(angle_->value()), Json(depth_->value())));
        width_->blockSignals(was);
    }
    void edited() {
        if (!stages_) return;  // still being built
        show_width();
        if (!answer_.is_null() || reading_) clear();
    }
    void clear() {
        ++revision_;
        reading_ = false;
        answer_ = plan_ = Json();
        copper_ = outline_ = holes_ = QPainterPath();
        result_->hide();
        status_->clear();
        editor_.canvas().update();
    }

    // A board file from the menu, dropped or on the command line goes to the field it belongs in.
    void open(const QString &file) {
        editor_.show_section("Circuit board");
        const std::string kind = extension(text(file));
        size_t which = kind == "drl" || kind == "xln" ? 2 : kind == "gko" || kind == "gm1" ? 1 : 0;
        if (which == 0 && read_file(file, 4 * 1024 * 1024).find(".FileFunction,Profile") != std::string::npos) which = 1;
        files_[which]->setText(file);
        status_->setText(QFileInfo(file).fileName() + (which == 0 ? " is the copper layer." : which == 1 ? " is the board outline." : " is the drill file.") +
                         " Add the board's other files, then choose Review board.");
    }

    const Json &boards() const {
        const Json &extras = editor_.document().extras();
        const Json *kept = member(extras, "pcbBoards");
        return kept && kept->is_array() ? *kept : kNone;
    }
    Json values() const {
        const Document &document = editor_.document();
        Json v = Json::object();
        const auto set = [&v](const char *name, Json value) { v[name] = std::move(value); };
        set("side", text(chosen(side_)));
        set("cornerX", corner_x_->value());
        set("cornerY", corner_y_->value());
        set("width", document.number("width"));
        set("height", document.number("height"));
        set("registered", !boards().empty() && register_->isChecked() ? boards().at(0) : Json());
        set("kind", text(chosen(kind_)));
        set("tip", tip_->value());
        set("angle", angle_->value());
        set("depth", depth_->value());
        set("toolWidth", width_->value());
        set("passes", passes_->value());
        set("overlapPercent", overlap_->value());
        set("arcTolerance", arc_->value());
        set("direction", text(chosen(direction_)));
        set("clip", clip_->isChecked());
        set("units", text(chosen(units_)));
        set("zeros", text(chosen(zeros_)));
        set("integer", integer_->value() < 1 ? Json() : Json(integer_->value()));
        set("decimal", decimal_->value() < 0 ? Json() : Json(decimal_->value()));
        set("drillDepth", drill_depth_->value());
        set("cutter", cutter_->value());
        set("cutDepth", cut_depth_->value());
        set("cutStep", cut_step_->value());
        set("peck", document.number("drill_peck"));
        const double point = document.number("drill_point_angle");
        set("pointAngle", point != 0 ? point : 118);
        double first = 0;
        for (const Json &object : document.objects()) {
            const Json *own = member(object, "operationSettings");
            if (own) first = std::max(first, number_of(*own, "tool_id"));
        }
        set("firstTool", first + 1);
        return v;
    }

    void review() {
        clear();
        const Json settings = values();
        Json files = Json::object();
        for (size_t i = 0; i < 3; ++i) {
            const QString name = files_[i]->text().trimmed();
            if (name.isEmpty()) continue;
            if (QFileInfo(name).size() > 4 * 1024 * 1024) throw ValueError("Board files up to 4 MiB can be imported");
            files[kBoardFiles[i]] = valid_utf8(read_file(name, 4 * 1024 * 1024 + 1));  // bytes that are not UTF-8 can only be in comments
        }
        const Json body = board_request(files, settings);
        status_->setText("Reading the board…");
        reading_ = true;
        background_.run([body] { return server::pcb_board(body); },
                        [this, settings, revision = revision_](const Json &answer) {
                            if (revision != revision_) return;
                            reading_ = false;
                            status_->clear();
                            if (answer.contains("error")) {
                                // A drill file that cannot be read without its format is corrected in the format fields.
                                const QString why = text(string_of(answer, "error"));
                                for (const char *word : {"drill", "units", "digits", "zeros"})
                                    if (why.contains(word, Qt::CaseInsensitive)) format_->open(true);
                                return editor_.say(why, true);
                            }
                            tried([&] { reviewed(answer, settings); });
                        });
    }
    void reviewed(const Json &answer, const Json &settings) {
        plan_ = board_plan(answer, settings);
        answer_ = answer;
        summary_->setText(bullets(board_summary(answer)));
        const std::vector<std::string> notes = board_warnings(answer);
        warning_title_->setVisible(!notes.empty());
        warnings_->setVisible(!notes.empty());
        warnings_->setText(bullets(notes));
        const Json *drill = member(answer, "drill"), *copper = member(answer, "copper"), *outline = member(answer, "outline");
        if (drill && drill->is_object()) {
            const Json &read = drill->at("interpretation");
            format_read_->setText("Read as " + text(format_words(read)) + ". If the holes are in the wrong places, state the format here and review again.");
            bool asked = format_guessed(read);
            for (const Json &each : drill->at("warnings")) asked = asked || each.get<std::string>().find("request") != std::string::npos;
            if (asked) format_->open(true);
            for (const Json &operation : drill->at("operations"))
                for (const Json &path : operation.at("paths")) {
                    const double r = operation.at("tool_diameter").get<double>() / 2;
                    holes_.addEllipse(QPointF(path.at(0).at(0).get<double>(), path.at(0).at(1).get<double>()), r, r);
                }
        }
        const auto trace = [](QPainterPath &to, const Json &line, bool close) {
            for (size_t i = 0; i < line.size(); ++i) {
                const QPointF p(line.at(i).at(0).get<double>(), line.at(i).at(1).get<double>());
                if (i) to.lineTo(p);
                else to.moveTo(p);
            }
            if (close) to.closeSubpath();
        };
        if (copper && copper->is_object())
            for (const Json &island : copper->at("copper")) {
                trace(copper_, island.at("shell"), true);
                for (const Json &hole : island.at("holes")) trace(copper_, hole, true);
            }
        if (outline && outline->is_object())
            for (const Json &path : outline->at("paths")) trace(outline_, path, false);
        result_->show();
        const size_t places = copper && copper->is_object() ? static_cast<size_t>(number_of(*copper, "unreachable_count")) : 0;
        status_->setText("Review ready: " + QString::number(plan_.at("objects").size()) + " objects for " + counted(static_cast<size_t>(number_of(plan_, "tools")), " tool", " tools") +
                         (places ? ". The cutter cannot reach " + counted(places, " place", " places") + ", marked in red." : QString(".")));
        editor_.say(status_->text());
        editor_.canvas().update();
    }
    void commit() {
        if (answer_.is_null()) return editor_.say("Review the board first", true);
        const Json answer = answer_, plan = plan_;
        const size_t objects = plan.at("objects").size(), stages = plan.at("layers").size();
        const std::vector<std::string> ids = new_ids("pcb_", stages);
        if (!editor_.act([&] {
                edit_within_file(
                    editor_.document(), [&](Document::Parts &parts) { add_board(parts.objects, parts.settings, parts.extras, answer, plan, ids); },
                    "The board exceeds the portable project size limit");
                editor_.select({editor_.document().objects().size() - 1});
            }))
            return;
        clear();
        status_->setText("Added " + QString::number(objects) + " objects in " + counted(stages, " stage", " stages") + ". Output is off for each: choose a stage below to make it the job.");
        editor_.say(status_->text());
    }

    // ---- the stages of the boards in the design
    std::vector<std::string> stage_ids() const {
        std::vector<std::string> out;
        const Json rows = editor_.document().layers();
        for (const Json &board : boards()) {
            const Json *layers = member(board, "layers");
            if (!layers || !layers->is_array()) continue;
            for (const Json &id : *layers)
                for (const Json &row : rows)
                    if (row.at("id") == id) out.push_back(id.get<std::string>());
        }
        return out;
    }
    bool output(const std::function<bool(const std::string &)> &on) {
        const std::vector<std::string> ids = stage_ids();
        return editor_.act([&] {
            Json rows = editor_.document().layers();
            for (Json &row : rows) {
                const std::string id = row.at("id").get<std::string>();
                if (std::find(ids.begin(), ids.end(), id) != ids.end()) row["output"] = on(id);
            }
            editor_.document().set_extra("designLayers", std::move(rows));
        });
    }
    void show_stages() {
        const bool any = !boards().empty(), registered = any && register_->isChecked();
        register_->setVisible(any);
        corner_x_->setEnabled(!registered);
        corner_y_->setEnabled(!registered);
        stages_->setVisible(any);
        Json now = Json::array();
        const Json rows = editor_.document().layers();
        for (const std::string &id : stage_ids())
            for (const Json &row : rows)
                if (row.at("id") == Json(id)) now.push_back(row);
        if (now == shown_) return;
        shown_ = now;
        while (QLayoutItem *item = stage_list_->takeAt(0)) {
            item->widget()->hide();
            item->widget()->deleteLater();  // it may be the one that was pressed
            delete item;
        }
        for (const Json &row : shown_) {
            const std::string id = row.at("id").get<std::string>();
            const QString name = text(string_of(row, "name"));
            const bool on = bool_of(row, "output");
            QPushButton *button = push(("stage_" + id).c_str(), name + (on ? " \xC2\xB7 output on" : ""), this, [this, id, name] {
                // One tool at a time: this stage on, the other board stages off. Other layers are left as they are.
                if (output([&](const std::string &each) { return each == id; }))
                    editor_.say(name + " is the job. Generate a preview; fit this stage's tool and set work Z before running it.");
            });
            QFont font = button->font();
            font.setBold(on);
            button->setFont(font);
            stage_list_->addWidget(button);
        }
    }

    // ---- on the drawing
    struct Mark {
        QPointF at;
        double radius, gap;  // gap: -1 when it is not known
    };
    std::vector<Mark> marks() const {
        std::vector<Mark> out;
        const auto take = [&out](const Json *places) {
            if (!places || !places->is_array()) return;
            for (const Json &place : *places) {
                const Json *at = member(place, "at");
                if (!at || !at->is_array() || at->size() != 2 || !at->at(0).is_number() || !at->at(1).is_number()) continue;
                const double gap = number_of(place, "gap", -1);
                out.push_back({QPointF(at->at(0).get<double>(), at->at(1).get<double>()), std::max(.6, std::max(0.0, gap) * 1.5), gap});
            }
        };
        if (const Json *copper = member(answer_, "copper")) take(member(*copper, "unreachable"));
        for (const Json &board : boards()) take(member(board, "unreachable"));
        return out;
    }
    void paint(QPainter &painter, const Canvas &canvas) const {
        if (!show_->isChecked()) return;
        painter.setRenderHint(QPainter::Antialiasing);
        painter.translate(canvas.to_screen(0, 0));
        painter.scale(canvas.scale(), -canvas.scale());
        const auto pen = [](const char *color, double width) { return QPen(QColor(color), width); };
        if (!copper_.isEmpty()) painter.fillPath(copper_, QColor(201, 119, 43, 102));
        painter.setPen(pen("#34495e", .3));
        painter.drawPath(outline_);
        painter.setPen(pen("#1f7a4d", .15));
        painter.setBrush(Qt::white);
        painter.drawPath(holes_);
        painter.setBrush(Qt::NoBrush);
        QPen ring(QColor("#c62828"), std::max(.3, 1.5 / canvas.scale()));
        painter.setPen(ring);
        for (const Mark &mark : marks()) painter.drawEllipse(mark.at, mark.radius, mark.radius);
    }

    Editor &editor_;
    QLineEdit *files_[3] = {};
    QComboBox *side_, *kind_, *direction_, *units_, *zeros_;
    QDoubleSpinBox *corner_x_, *corner_y_, *tip_, *angle_, *depth_, *width_, *passes_, *overlap_, *arc_, *drill_depth_, *cutter_, *cut_depth_, *cut_step_;
    QSpinBox *integer_, *decimal_;
    QCheckBox *register_, *clip_, *show_;
    Section *format_;
    QLabel *format_read_, *summary_, *warning_title_, *warnings_, *status_;
    QWidget *result_, *stages_ = nullptr;
    QVBoxLayout *stage_list_;
    Json answer_, plan_, shown_;
    QPainterPath copper_, outline_, holes_;
    unsigned revision_ = 0;
    bool reading_ = false;
    Background background_;
};

}  // namespace

QWidget *board_panel(Editor &editor) { return new Board(editor); }

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite
