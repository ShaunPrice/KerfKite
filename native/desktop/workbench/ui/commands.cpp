// The command line over the drawing and the CAD script editor (cad-commands.js).
#include <QBoxLayout>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QShortcut>
#include <QStackedWidget>
#include <QToolButton>
#include <QUuid>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <memory>

#include "../../form.hpp"
#include "../../view3d.hpp"
#include "../core/commands.hpp"
#include "../core/macros.hpp"
#include "inside.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

using namespace workbench;

namespace {

Json field(const Json &object, const char *name) {
    if (!object.is_object()) return Json();
    const auto found = object.find(name);
    return found == object.end() ? Json() : *found;
}

void tell(QLabel *label, const QString &text, bool error) {
    label->setText(text);
    label->setVisible(!text.isEmpty());
    mark_error(label, error);
}

}  // namespace

// What a script is to become: a new object, or the one it was opened from as it then was.
struct Target {
    unsigned epoch = 0;
    int object = -1;
    Json original, feature, model, overrides, parameters;
    std::string source, name;
};

class Scripts : public QObject {
public:
    using Compiled = std::function<void(const Json &result)>;

    explicit Scripts(Editor &editor) : QObject(&editor), editor_(editor) {
        QObject::connect(&editor, &Editor::document_replaced, this, [this] { ++epoch_; });
    }

    unsigned epoch() const { return epoch_; }

    Json part() const {
        const CadLinks &links = cad_links(editor_);
        Json model = links.part ? links.part() : editor_.document().extra("solidCAD");
        return model.is_object() ? model : Json::parse(R"({"version":1,"parameters":{},"features":[]})");
    }

    Target target(bool chosen) const {
        Target out;
        out.epoch = epoch_;
        out.model = part();
        const bool solid = inside(editor_).views->solid();
        const CadLinks &links = cad_links(editor_);
        if (chosen && solid && links.selected_script) out.feature = links.selected_script();
        if (const int index = editor_.selected(); chosen && !solid && index >= 0) {
            const Json &object = editor_.document().objects().at(static_cast<size_t>(index));
            if (field(field(object, "scad"), "source").is_string()) {
                out.object = index;
                out.original = object;
            }
        }
        const Json scad = field(out.original, "scad");
        out.overrides = out.object >= 0 ? field(scad, "overrides") : field(out.feature, "scriptParameters");
        out.parameters = field(out.object >= 0 ? scad : Json(), "parameters");
        if (out.parameters.is_null()) out.parameters = field(out.model, "parameters");
        out.source = string_of(out.feature, "source", string_of(scad, "source"));
        return out;
    }

    void check(const Target &target) const {
        if (target.epoch != epoch_) throw ValueError("The project changed. Reopen the editor to apply this script.");
        const Json &objects = editor_.document().objects();
        if (target.object >= 0) {
            if (static_cast<size_t>(target.object) >= objects.size() || objects.at(static_cast<size_t>(target.object)) != target.original)
                throw ValueError("The drawing object changed. Reopen its script before applying.");
        } else if (part() != target.model) throw ValueError("The part changed. Reopen its script before applying.");
    }

    void compile(const std::string &source, const Target &target, const Compiled &done, const Told &told) {
        if (words_of(source).empty()) return told("Enter a CAD expression, for example cube([40,25,5]);", true);
        Json request = Json::object();
        request["source"] = source;
        if (!target.parameters.is_null()) request["parameters"] = target.parameters;
        if (!target.overrides.is_null()) request["overrides"] = target.overrides;
        ask("/api/cad-script", std::move(request), done, told);
    }

    // Puts a compiled script into the design.
    void commit(const std::string &source, const Json &result, const Target &target, const std::string &name, const Told &told) {
        try {
            check(target);
            if (result.at("dimension") == Json(3)) commit_solid(source, result, target, told);
            else commit_drawing(source, result, target, name, told);
        } catch (const std::exception &e) {
            told(e.what(), true);
        }
    }

    void execute(const QString &typed, const Told &told) {
        const std::string line = text(typed.trimmed());
        Words args = words_of(line);
        if (args.empty()) return;
        const std::string action = lower(args.front());
        args.erase(args.begin());
        try {
            if (action == "macros" || (action == "macro" && args.empty())) {
                open_macros(editor_);
                return told("Macro library opened.", false);
            }
            if (action == "macro") {
                const Json call = macro_call(args);
                return run_saved_macro(editor_, call.at("name").get<std::string>(), call.at("parameters"), told);
            }
            if (action == "text") return told(add_text(line, args), false);
            if (line.find('(') != std::string::npos) {
                const Target fresh = target(false);
                return compile(line, fresh, [this, line, fresh, told](const Json &result) { commit(line, result, fresh, "Scripted drawing", told); }, told);
            }
            if (is_shape(action)) {
                const Json shape = drawing_instruction(action, args, editor_.document().number("width"), editor_.document().number("height"));
                add({shape});
                inside(editor_).views->open(false);
                return told("Added " + text(shape.at("name").get<std::string>()).toLower() + ".", false);
            }
            if (action == "script" || action == "edit") {
                open_cad_script(editor_, action == "edit");
                return told("CAD script editor opened.", false);
            }
            const Json view = view_instruction(action, args);
            inside(editor_).views->apply(view.at("name").get<std::string>(), view.at("args").get<std::vector<double>>());
            std::string said = action == "view" ? std::string() : line;
            if (action == "view")
                for (const std::string &word : args) said += (said.empty() ? "" : " ") + word;
            told("View · " + text(said), false);
        } catch (const std::exception &e) {
            told(e.what(), true);
        }
    }

    void run(const Json &macro, const Told &told) {
        try {
            const std::string name = string_of(macro, "name"), kind = string_of(macro, "kind"), source = string_of(macro, "source");
            if (words_of(name).empty() || !field(macro, "source").is_string() || source.size() > kMacroSource) throw ValueError("Supply a named macro with up to 64 KiB of source.");
            const Json parameters = field(macro, "parameters").is_null() ? Json::object() : field(macro, "parameters");
            if (kind == "commands") {
                const Json plan = macro_commands(source, parameters, editor_.document().number("width"), editor_.document().number("height"));
                return told(text(run_commands(name, plan)), false);
            }
            if (kind != "scad") throw ValueError("Choose a drawing command sequence or a CAD script.");
            Target fresh = target(false);
            fresh.overrides = parameters;
            fresh.name = name;
            compile(source, fresh, [this, source, fresh, name, told](const Json &result) { commit(source, result, fresh, name, told); }, told);
        } catch (const std::exception &e) {
            told(e.what(), true);
        }
    }

private:
    void ask(const char *path, Json request, const Compiled &done, const Told &told) {
        QPointer<Scripts> alive(this);
        editor_.workstation().ask("POST", path, std::move(request), [alive, done, told](const Json &answer) {
            if (!alive) return;
            if (answer.contains("error")) told(text(string_of(answer, "error")), true);
            else done(answer);
        });
    }

    // One step to undo; what the document refuses is thrown.
    void change(const std::function<void(Document::Parts &)> &edit) {
        std::string refused;
        const bool done = editor_.act([&] {
            try {
                editor_.document().edit(edit);
            } catch (const std::exception &e) {
                refused = e.what();
                throw;
            }
        });
        if (!done) throw ValueError(refused);
    }

    std::string layer() const { return editor_.document().active_layer(); }

    void add(const std::vector<Json> &shapes, const Json &scad = Json()) {
        const size_t first = editor_.document().objects().size();
        change([&](Document::Parts &parts) {
            for (Json shape : shapes) {
                shape["designLayerId"] = layer();
                if (!scad.is_null()) shape["scad"] = scad;
                parts.objects.push_back(std::move(shape));
            }
        });
        if (!shapes.empty()) editor_.select({first + shapes.size() - 1});
    }

    static void check_size(const Json &paths, const Json &objects, int without, const char *refusal) {
        size_t count = paths.size(), points = 0;
        for (const Json &path : paths) points += path.size();
        for (size_t i = 0; i < objects.size(); ++i) {
            if (static_cast<int>(i) == without) continue;
            count += objects.at(i).at("paths").size();
            for (const Json &path : objects.at(i).at("paths")) points += path.size();
        }
        if (count > 3000 || points > 100000) throw ValueError(refusal);
    }

    QString add_text(const std::string &line, Words args) {
        const CadLinks &links = cad_links(editor_);
        if (!links.text_paths) throw ValueError("Text is set in the Text tab.");
        if (args.size() < 2) throw ValueError("Use text height [x y] words.");
        const double height = numeric({args[0]})[0];
        double x = 0, y = 0;
        size_t skip = 2;  // the command and the height
        if (args.size() > 3) try {
                const std::vector<double> at = numeric({args[1], args[2]});
                x = at[0], y = at[1];
                skip = 4;
            } catch (const ValueError &) {
            }
        if (height <= 0) throw ValueError("Use text height [x y] words with a positive height.");
        // The words as they were typed, with the spaces between them.
        size_t from = 0;
        for (size_t i = 0; i < skip; ++i) from = line.find_first_not_of(" \t", line.find_first_of(" \t", from));
        std::string words = line.substr(from);
        if (words.size() > 1 && words.front() == '"' && words.back() == '"') words = words.substr(1, words.size() - 2);
        Json paths = links.text_paths(words, height);
        for (Json &path : paths)
            for (Json &p : path) p = Json::array({Json(p.at(0).get<double>() + x), Json(p.at(1).get<double>() + y)});
        if (!paths.is_array() || paths.empty()) throw ValueError("There is nothing to draw in these words.");
        const Box box = bounds_of(paths);
        if (box[0] < -1e-9 || box[1] < -1e-9 || box[2] > editor_.document().number("width") + 1e-9 || box[3] > editor_.document().number("height") + 1e-9)
            throw ValueError("Shape exceeds the work area. Change its dimensions or position.");
        Json shape = Json::object();
        shape["name"] = words;
        shape["paths"] = std::move(paths);
        add({shape});
        inside(editor_).views->open(false);
        return "Added text.";
    }

    // Every line has been checked; a view that cannot be shown puts everything back.
    std::string run_commands(const std::string &name, const Json &plan) {
        Views &views = *inside(editor_).views;
        std::vector<Json> shapes;
        std::vector<Box> boxes;
        Json paths = Json::array();
        for (const Json &step : plan)
            if (step.contains("shape")) paths.push_back(step.at("shape").at("paths").at(0));
        check_size(paths, editor_.document().objects(), -1, "Macro exceeds the project path or vertex limit.");
        const Views::State before = views.state();
        std::string at;
        try {
            for (const Json &step : plan) {
                at = step.at("line").dump();
                if (step.contains("shape")) {
                    shapes.push_back(step.at("shape"));
                    boxes.push_back(bounds_of(shapes.back().at("paths")));
                    if (views.solid()) views.open(false);
                } else views.apply(step.at("view").at("name").get<std::string>(), step.at("view").at("args").get<std::vector<double>>(), Views::On::Current, boxes);
            }
            at.clear();
            if (!shapes.empty()) add(shapes);
        } catch (const std::exception &e) {
            views.restore(before);
            throw ValueError(at.empty() ? std::string(e.what()) : "Line " + at + ": " + e.what());
        }
        const auto count = [](size_t n, const char *what) { return plain(static_cast<double>(n), 0) + " " + what + (n == 1 ? "" : "s"); };
        return name + " · " + count(shapes.size(), "drawing object") + " · " + count(plan.size(), "command");
    }

    void commit_drawing(const std::string &source, const Json &result, const Target &target, const std::string &name, const Told &told) {
        if (!target.feature.is_null()) throw ValueError("This solid feature now produces a drawing. Use New to add the drawing separately.");
        if (target.object < 0) {
            const Json placed = place_on_bed(result.at("profiles"), editor_.document().number("width"), editor_.document().number("height"));
            const double dx = placed.at("dx").get<double>(), dy = placed.at("dy").get<double>();
            const std::string moved = dx != 0 || dy != 0 ? " · placed on bed at offset " + plain(dx, 3) + ", " + plain(dy, 3) + " mm" : std::string();
            finish_drawing(source, target, name, placed.at("paths"));
            return told(text("Applied drawing · " + sizes(result) + moved), false);
        }
        if (!field(target.original, "powers").is_null() || !field(target.original, "depths").is_null())
            throw ValueError("This object contains per-vertex machining data. Use New to keep its machining data intact.");
        // The old source drawn again says how the object has been moved, turned and scaled since.
        compile(target.source, target, [this, source, result, target, name, told](const Json &old) {
            try {
                check(target);
                finish_drawing(source, target, name, map_drawing(old.at("profiles"), target.original.at("paths"), result.at("profiles")));
                told(text("Applied drawing · " + sizes(result)), false);
            } catch (const std::exception &e) {
                told(e.what(), true);
            }
        }, told);
    }

    void finish_drawing(const std::string &source, const Target &target, const std::string &name, const Json &paths) {
        const Box box = bounds_of(paths);
        const double slack = 1e-6;
        if (box[0] < -slack || box[1] < -slack || box[2] > editor_.document().number("width") + slack || box[3] > editor_.document().number("height") + slack)
            throw ValueError("The drawing exceeds the bed. Change the dimensions or placement before applying.");
        check_size(paths, editor_.document().objects(), target.object, "This drawing exceeds the project path or vertex limit.");
        Json scad = Json::object();
        scad["source"] = source;
        if (!target.parameters.is_null()) scad["parameters"] = target.parameters;
        if (!target.overrides.is_null()) scad["overrides"] = target.overrides;
        if (target.object >= 0) {
            const auto index = static_cast<size_t>(target.object);
            change([&](Document::Parts &parts) {
                parts.objects.at(index)["paths"] = paths;
                parts.objects.at(index)["scad"] = scad;
            });
            editor_.select({index});
        } else {
            Json shape = Json::object();
            shape["name"] = name.empty() ? "Scripted drawing" : name;
            shape["paths"] = paths;
            add({shape}, scad);
        }
        inside(editor_).views->open(false);
    }

    void commit_solid(const std::string &source, const Json &result, const Target &target, const Told &told) {
        if (target.object >= 0) throw ValueError("This drawing produces a solid now. Use New to add it as a solid feature.");
        Json model = target.model;
        Json &features = model["features"];
        std::string id;
        if (!target.feature.is_null()) {
            id = string_of(target.feature, "id");
            const auto found = std::find_if(features.begin(), features.end(), [&](const Json &f) { return string_of(f, "id") == id && string_of(f, "kind") == "script"; });
            if (found == features.end()) throw ValueError("The scripted feature has been removed.");
            (*found)["source"] = source;
        } else {
            if (features.size() >= 64) throw ValueError("A part may contain up to 64 features.");
            const std::string stem = target.name.empty() ? "script" : text(text(target.name).left(64));
            for (int n = 1; id.empty(); ++n) {
                const std::string next = stem + plain(n, 0);
                if (std::none_of(features.begin(), features.end(), [&](const Json &f) { return string_of(f, "id") == next; })) id = next;
            }
            Json feature = Json::object();
            feature["id"] = id;
            feature["kind"] = "script";
            feature["op"] = "add";
            feature["source"] = source;
            if (!target.overrides.is_null()) feature["scriptParameters"] = target.overrides;
            features.push_back(std::move(feature));
        }
        Json request = Json::object();
        request["model"] = model;
        ask("/api/solid-cad", std::move(request), [this, result, target, model, id, told](const Json &) {
            try {
                if (target.epoch != epoch_ || part() != target.model) throw ValueError("The part changed during the build. Reopen the script before applying.");
                if (const CadLinks &links = cad_links(editor_); links.set_part) links.set_part(model, id);
                else
                    change([&](Document::Parts &parts) {
                        parts.extras["solidCAD"] = model;
                        parts.extras["solidRevision"] = text(QUuid::createUuid().toString(QUuid::WithoutBraces));  // what was made from it is out of date
                    });
                inside(editor_).views->open(true);
                told(text("Applied " + id + " · " + sizes(result)), false);
            } catch (const std::exception &e) {
                told(e.what(), true);
            }
        }, told);
    }

    Editor &editor_;
    unsigned epoch_ = 0;
};

// ---- the script editor ---------------------------------------------------------------------------------------

namespace {

// A flat result, filled, with its holes open.
class RegionView : public QWidget {
public:
    RegionView() { setMinimumSize(200, 200); }
    void show_region(const Json &profiles, const Json &bounds) {
        path_ = QPainterPath();
        path_.setFillRule(Qt::OddEvenFill);
        for (const Json &ring : profiles) {
            for (size_t i = 0; i < ring.size(); ++i) {
                const QPointF p(ring.at(i).at(0).get<double>(), ring.at(i).at(1).get<double>());
                i ? path_.lineTo(p) : path_.moveTo(p);
            }
            path_.closeSubpath();
        }
        box_ = QRectF(QPointF(bounds.at(0).get<double>(), bounds.at(1).get<double>()), QPointF(bounds.at(2).get<double>(), bounds.at(3).get<double>()));
        update();
    }
    void clear() {
        path_ = QPainterPath();
        update();
    }
    void reset() {
        zoom_ = 1;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(rect(), QColor("#233b47"));
        if (path_.isEmpty()) return;
        painter.setRenderHint(QPainter::Antialiasing);
        const double scale = 0.83 * zoom_ * std::min(width() / std::max(box_.width(), 0.001), height() / std::max(box_.height(), 0.001));
        painter.translate(width() / 2.0, height() / 2.0);
        painter.scale(scale, -scale);
        painter.translate(-box_.center());
        QPen pen(QColor("#b9eae6"), 1.4);
        pen.setCosmetic(true);
        painter.setPen(pen);
        painter.setBrush(QColor("#85cbc6"));
        painter.drawPath(path_);
    }
    void wheelEvent(QWheelEvent *event) override {
        zoom_ = std::max(0.2, std::min(8.0, zoom_ * (event->angleDelta().y() > 0 ? 1.15 : 1 / 1.15)));
        update();
        event->accept();
    }

private:
    QPainterPath path_;
    QRectF box_;
    double zoom_ = 1;
};

QString grouped(double value) {
    QString out = QLocale(QLocale::English).toString(value, 'f', 2);
    while (out.endsWith('0')) out.chop(1);
    if (out.endsWith('.')) out.chop(1);
    return out;
}

}  // namespace

class ScriptEditor : public Beside {
public:
    explicit ScriptEditor(Editor &editor) : Beside(editor, "cad-script-dialog", "CAD script", {960, 620}), scripts_(*inside(editor).scripts) {
        auto *column = new QVBoxLayout(this);
        target_ = new QLabel;
        target_->setObjectName("cad-script-target");
        column->addWidget(target_);
        auto *tools = new QHBoxLayout;
        column->addLayout(tools);
        tools->addWidget(push("cad-script-new", "New", this, [this] {
            if (!may_replace()) return;
            set_source(scripts_.target(false), QString());
            source_->setFocus();
        }));
        tools->addWidget(push("cad-script-load", "Open .scad…", this, [this] {
            const QString chosen = QFileDialog::getOpenFileName(this, "Open a CAD script", QString(), "CAD scripts (*.scad)");
            if (!chosen.isEmpty()) load(chosen);
        }));
        tools->addWidget(push("cad-script-save", "Save .scad…", this, [this] {
            const QString chosen = QFileDialog::getSaveFileName(this, "Save the CAD script", file_, "CAD scripts (*.scad)");
            if (!chosen.isEmpty()) save(chosen);
        }));
        examples_ = new QComboBox;
        examples_->setObjectName("cad-script-examples");
        examples_->setAccessibleName("Load a script example");
        examples_->addItem("Examples…");
        for (const Example &each : kExamples) examples_->addItem(each.label);
        tools->addWidget(examples_);
        tools->addStretch(1);
        QObject::connect(examples_, &QComboBox::activated, this, [this](int row) {
            examples_->setCurrentIndex(0);
            if (row < 1 || !may_replace()) return;
            const Example &example = kExamples[row - 1];
            set_source(scripts_.target(false), example.source, QString(example.key) + ".scad");
            source_->setFocus();
        });
        auto *panes = new QGridLayout;
        column->addLayout(panes, 1);
        source_ = new QPlainTextEdit;
        source_->setObjectName("cad-script-source");
        source_->setAccessibleName("Source");
        source_->setLineWrapMode(QPlainTextEdit::NoWrap);
        source_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        source_->setTabStopDistance(2 * source_->fontMetrics().horizontalAdvance(' '));
        source_->setStyleSheet("QPlainTextEdit{background:#172d36;color:#ecf5ef}");
        auto *source_label = new QLabel("&Source");
        source_label->setBuddy(source_);
        panes->addWidget(source_label, 0, 0);
        panes->addWidget(source_, 1, 0);
        auto *title = new QHBoxLayout;
        title->addWidget(new QLabel("Geometry preview"), 1);
        title->addWidget(push("cad-preview-fit", "Reset view", this, [this] { reset_view(); }));
        panes->addLayout(title, 0, 1);
        stage_ = new QStackedWidget;
        stage_->setObjectName("cad-script-canvas");
        stage_->addWidget(flat_ = new RegionView);
        stage_->addWidget(solid_ = new View3D);
        flat_->setAccessibleName("Script geometry preview");
        solid_->setAccessibleName("Script geometry preview, drag a solid to orbit");
        panes->addWidget(stage_, 1, 1);
        panes->setColumnStretch(0, 1);
        panes->setColumnStretch(1, 1);
        panes->setRowStretch(1, 1);
        metrics_ = new QLabel;
        metrics_->setObjectName("cad-script-metrics");
        metrics_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        panes->addWidget(metrics_, 2, 1);
        auto *bottom = new QHBoxLayout;
        column->addLayout(bottom);
        feedback_ = new QLabel;
        feedback_->setObjectName("cad-script-feedback");
        feedback_->setWordWrap(true);
        feedback_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        bottom->addWidget(feedback_, 1);
        bottom->addWidget(preview_button_ = push("cad-script-preview", "Preview (F5)", this, [this] { build(nullptr); }));
        bottom->addWidget(apply_ = push("cad-script-apply", "Apply (" + QKeySequence("Ctrl+Return").toString(QKeySequence::NativeText) + ")", this, [this] { apply(); }));
        apply_->setDefault(false);
        for (const char *keys : {"F5", "F6", "Ctrl+Return", "Ctrl+Enter"}) {
            auto *shortcut = new QShortcut(QKeySequence(keys), this);
            const bool only_preview = std::string(keys) == "F5";
            QObject::connect(shortcut, &QShortcut::activated, this, [this, only_preview] {
                if (applying_) return;
                only_preview ? build(nullptr) : apply();
            });
        }
        QObject::connect(source_, &QPlainTextEdit::textChanged, this, [this] {
            if (setting_) return;
            clear_preview();
            tell(feedback_, "Source changed. Preview or apply to rebuild.", false);
        });
        QObject::connect(&editor, &Editor::document_replaced, this, [this] {
            open_ = false;
            clear_preview();
            hide();
        });
    }

    bool edited() const { return open_ && source_->toPlainText() != last_; }

    void open_chosen(bool only_chosen) {
        if (applying_) return;
        const Target next = scripts_.target(true);
        if (only_chosen && next.object < 0 && next.feature.is_null()) throw ValueError("Select a scripted drawing or solid feature to edit.");
        if (!open_ || !same(next)) {
            if (!may_replace()) return;
            set_source(next, next.source.empty() ? QString(kExamples[1].source) : text(next.source));
        }
        bring();
        source_->setFocus();
    }

    void load(const QString &name) {
        try {
            if (applying_) return;
            if (QFileInfo(name).size() > 65536) throw ValueError("Open a .scad file up to 64 KiB.");
            const std::string source = read_file(name, 65536);
            if (!may_replace()) return;
            set_source(scripts_.target(false), text(source), QFileInfo(name).fileName());
            bring();
            source_->setFocus();
        } catch (const std::exception &e) {
            tell(feedback_, e.what(), true);
            if (!isVisible()) editor_.say(e.what(), true);
        }
    }

    void save(const QString &name) {
        try {
            write_file(name, text(source_->toPlainText()));
            tell(feedback_, "Saved " + QFileInfo(name).fileName() + ".", false);
        } catch (const std::exception &e) {
            tell(feedback_, e.what(), true);
        }
    }

private:
    bool same(const Target &b) const {
        return active_.epoch == b.epoch && active_.object == b.object && active_.original == b.original && active_.model == b.model &&
               string_of(active_.feature, "id") == string_of(b.feature, "id");
    }
    bool may_replace() { return !edited() || editor_.ask_yes("Discard the unapplied script edits?"); }

    void clear_preview() {
        ++ticket_;
        preview_ = Json();
        flat_->clear();
        solid_->clear();
        metrics_->clear();
    }
    void reset_view() {
        flat_->reset();
        solid_->look(View3D::View::Iso);
    }

    void set_source(const Target &target, const QString &source, const QString &file = "design.scad") {
        active_ = target;
        open_ = true;
        file_ = file;
        setting_ = true;
        source_->setPlainText(source);
        setting_ = false;
        last_ = source_->toPlainText();
        clear_preview();
        reset_view();
        target_->setText(!target.feature.is_null() ? "Editing feature · " + text(string_of(target.feature, "id"))
                         : target.object >= 0      ? "Editing drawing · " + text(string_of(target.original, "name"))
                                                   : "New geometry");
        tell(feedback_, "Preview the source, then apply it to the project.", false);
    }

    // Compiles what is typed and shows it. `then` hears a preview that is still wanted, or null when there is none.
    void build(const std::function<void(const Json &)> &then) {
        const auto fail = [this, then](const QString &message) {
            tell(feedback_, message, true);
            if (then) then(Json());
        };
        try {
            scripts_.check(active_);
        } catch (const std::exception &e) {
            return fail(e.what());
        }
        const QString typed = source_->toPlainText();
        const unsigned ticket = ++ticket_;
        tell(feedback_, "Building preview…", false);
        const auto wanted = [this, ticket] { return ticket == ticket_ && isVisible(); };
        scripts_.compile(text(typed), active_, [this, then, fail, wanted](const Json &result) {
            if (!wanted()) return then ? then(Json()) : void();
            try {
                scripts_.check(active_);
            } catch (const std::exception &e) {
                return fail(e.what());
            }
            show_result(result);
            if (then) then(result);
        }, [then, fail, wanted](const QString &message, bool) {
            if (wanted()) fail(message);
            else if (then) then(Json());
        });
    }

    void show_result(const Json &result) {
        preview_ = result;
        const bool flat = result.at("dimension") == Json(2);
        if (flat) flat_->show_region(result.at("profiles"), result.at("bounds"));
        else {
            Mesh3D mesh;
            for (const Json &v : result.at("vertices")) mesh.points.emplace_back(v.at(0).get<float>(), v.at(1).get<float>(), v.at(2).get<float>());
            for (const Json &t : result.at("triangles")) mesh.triangles.push_back({t.at(0).get<int>(), t.at(1).get<int>(), t.at(2).get<int>()});
            mesh.color = QColor("#85cbc6");
            mesh.edges = true;
            solid_->show({mesh}, {});
        }
        stage_->setCurrentIndex(flat ? 0 : 1);
        metrics_->setText(QString(flat ? "2D · " : "3D · ") + text(sizes(result)) + " · " + grouped(number_of(result, flat ? "area" : "volume")) + (flat ? " mm²" : " mm³"));
        tell(feedback_, flat ? "Drawing preview · XY plane" : "Drag to orbit. Scroll to zoom.", false);
    }

    void busy(bool on) {
        applying_ = on;
        source_->setReadOnly(on);
        for (auto *button : findChildren<QPushButton *>()) button->setEnabled(!on);
        examples_->setEnabled(!on);
    }

    void apply() {
        if (applying_) return;
        busy(true);
        const auto put = [this](const Json &result) {
            if (result.is_null()) return busy(false);
            const QString name = file_ == "design.scad" ? "Scripted drawing" : QFileInfo(file_).completeBaseName();
            scripts_.commit(text(source_->toPlainText()), result, active_, text(name), [this](const QString &message, bool error) {
                busy(false);
                if (error) return tell(feedback_, message, true);
                open_ = false;
                hide();
                said_ ? said_(message, false) : editor_.say(message);
            });
        };
        if (!preview_.is_null()) put(Json(preview_));
        else build(put);
    }

public:
    Told said_;  // the command bar's answer line

private:
    Scripts &scripts_;
    Target active_;
    bool open_ = false, applying_ = false, setting_ = false;
    QString last_, file_ = "design.scad";
    unsigned ticket_ = 0;
    Json preview_;
    QLabel *target_, *metrics_, *feedback_;
    QComboBox *examples_;
    QPlainTextEdit *source_;
    QStackedWidget *stage_;
    RegionView *flat_;
    View3D *solid_;
    QPushButton *preview_button_, *apply_;
};

// ---- the bar over the drawing --------------------------------------------------------------------------------

namespace {

// The command's field: up and down recall what was entered, Tab completes a word.
class CommandLine : public QLineEdit {
public:
    explicit CommandLine(Editor &editor) : editor_(editor) {
        setObjectName("cad-command");
        setAccessibleName("Command");
        setPlaceholderText("rect 60 30 or view top");
        setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    }
    std::function<void()> left;
    void entered(const QString &line) {
        if (history_.isEmpty() || history_.last() != line) history_ << line;
        if (history_.size() > 40) history_.removeFirst();
        cursor_ = static_cast<int>(history_.size());
        draft_.clear();
    }
    void complete() {
        static const QStringList names = {"rect ", "rectangle ", "circle ", "line ", "text ", "view ", "fit", "fit drawing", "fit bed", "zoom ", "pan ", "orbit ", "iso", "top", "bottom",
                                          "front", "back", "left", "right", "script", "edit", "macros", "macro ", "help"};
        const QString typed = text();
        QStringList all;
        for (const QString &name : names)
            if (name.startsWith(typed, Qt::CaseInsensitive)) all << name;
        if (typed.startsWith("macro ", Qt::CaseInsensitive)) try {
                for (const Json &macro : saved_macros(editor_)) {
                    const QString name = "macro " + kerfkite::desktop::text(string_of(macro, "name"));
                    if (name.startsWith(typed, Qt::CaseInsensitive)) all << name;
                }
            } catch (const std::exception &) {  // the macro library says what is wrong with it
            }
        if (all.isEmpty()) return;
        // As far as they agree.
        QString common = all.first();
        for (const QString &each : all)
            while (!each.startsWith(common, Qt::CaseInsensitive)) common.chop(1);
        if (common.size() > typed.size() || all.size() == 1) setText(common);
        if (all.size() > 1) setToolTip(all.join("\n"));
    }

protected:
    bool event(QEvent *event) override {
        if (event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_Tab && key->modifiers() == Qt::NoModifier && !text().isEmpty()) {
                const QString before = text();
                complete();
                if (text() != before) return true;
            }
        }
        return QLineEdit::event(event);
    }
    void keyPressEvent(QKeyEvent *key) override {
        if (key->key() == Qt::Key_Escape) {
            if (bool_of(editor_.status(), "active")) return;  // it was for the machine: what is typed stays
            editor_.canvas().setFocus();
            if (left) left();
            return;
        }
        if ((key->key() == Qt::Key_Up || key->key() == Qt::Key_Down) && !history_.isEmpty()) {
            if (cursor_ == history_.size()) draft_ = text();
            cursor_ = std::min(static_cast<int>(history_.size()), std::max(0, cursor_ + (key->key() == Qt::Key_Up ? -1 : 1)));
            setText(cursor_ == history_.size() ? draft_ : history_.at(cursor_));
            return;
        }
        QLineEdit::keyPressEvent(key);
    }

private:
    Editor &editor_;
    QStringList history_;
    int cursor_ = 0;
    QString draft_;
};

// Points picked on the drawing are typed for the operator, with the shape they make shown at the pointer.
class PointPicker : public CanvasTool {
public:
    PointPicker(Editor &editor, QLineEdit *line) : editor_(editor), line_(line) {}
    std::function<void()> done;
    bool press(Canvas &, QPointF at, QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton) return false;
        const QPointF p = snapped(at, event->modifiers());
        QString typed = line_->text();
        if (!typed.isEmpty() && !typed.endsWith(' ')) typed += ' ';
        line_->setText(typed + words(p));
        line_->setFocus();
        editor_.canvas().update();
        return true;
    }
    bool move(Canvas &canvas, QPointF at, QMouseEvent *event) override {
        at_ = snapped(at, event->modifiers());
        shown_ = true;
        canvas.update();
        return true;
    }
    void ended() override {
        shown_ = false;
        if (done) done();
    }
    void paint(QPainter &painter, const Canvas &canvas) override {
        if (!shown_) return;
        const QPointF at = canvas.to_screen(at_.x(), at_.y());
        painter.setPen(QPen(QColor("#0c6668"), 1, Qt::DashLine));
        painter.drawLine(QPointF(0, at.y()), QPointF(canvas.width(), at.y()));
        painter.drawLine(QPointF(at.x(), 0), QPointF(at.x(), canvas.height()));
        painter.setPen(QPen(QColor("#c77829"), 2));
        Words tokens = words_of(kerfkite::desktop::text(line_->text() + ' ' + words(at_)));
        const std::string action = tokens.empty() ? std::string() : lower(tokens.front());
        if (is_shape(action)) try {
                tokens.erase(tokens.begin());
                const Json shape = drawing_instruction(action, tokens, editor_.document().number("width"), editor_.document().number("height"));
                QPolygonF outline;
                for (const Json &p : shape.at("paths").at(0)) outline << canvas.to_screen(p.at(0).get<double>(), p.at(1).get<double>());
                painter.drawPolyline(outline);
            } catch (const ValueError &) {  // not yet a whole shape
            }
        painter.setPen(QColor("#203744"));
        painter.drawText(at + QPointF(8, -8), words(at_));
    }

private:
    static QPointF snapped(QPointF at, Qt::KeyboardModifiers held) {  // to whole millimetres, or to hundredths with Alt
        const double unit = held & Qt::AltModifier ? 100 : 1;
        return {std::round(at.x() * unit) / unit, std::round(at.y() * unit) / unit};
    }
    static QString words(QPointF p) { return kerfkite::desktop::text(plain(p.x(), 2) + " " + plain(p.y(), 2)); }
    Editor &editor_;
    QLineEdit *line_;
    QPointF at_;
    bool shown_ = false;
};

}  // namespace

class CommandBar : public QWidget {
public:
    explicit CommandBar(Editor &editor) : editor_(editor) {
        setObjectName("cad-console");
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(6, 4, 6, 2);
        column->setSpacing(2);
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        line_ = new CommandLine(editor);
        label_ = new QLabel("Command");
        label_->setBuddy(line_);
        label_->setToolTip("Press / to type a command.");
        row->addWidget(label_);
        row->addWidget(line_, 1);
        row->addWidget(run_ = push("cad-command-run", "Run", this, [this] { enter(); }));
        pick_ = new QToolButton;
        pick_->setObjectName("cad-command-pick");
        pick_->setText("Pick");
        pick_->setAccessibleName("Pick a point on the drawing");
        pick_->setCheckable(true);
        pick_->setToolTip("Click the drawing to type its coordinates into the command. Hold Alt for hundredths of a millimetre.");
        row->addWidget(pick_);
        row->setSpacing(4);
        row->addWidget(script_ = push("cad-script-open", "Script…", this, [this] { open_cad_script(editor_); }));
        row->addWidget(macros_ = push("cad-macros-open", "Macros…", this, [this] { open_macros(editor_); }));
        help_ = new QToolButton;
        help_->setObjectName("cad-command-help");
        help_->setText("?");
        help_->setAccessibleName("Command reference");
        help_->setCheckable(true);
        row->addWidget(help_);
        // As narrow as their words, so that the line has the room.
        for (auto *button : findChildren<QPushButton *>()) button->setFixedWidth(button->fontMetrics().horizontalAdvance(button->text()) + 18);
        line_->setMinimumWidth(90);
        result_ = new QLabel;
        result_->setObjectName("cad-command-result");
        result_->setWordWrap(true);
        result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        result_->hide();
        column->addWidget(result_);
        reference_ = new QLabel(
            "<b>Draw in mm</b> <code>rect width height [x y]</code> · <code>circle radius [cx cy]</code> · <code>line x1 y1 x2 y2</code> · <code>text height [x y] words</code>"
            "<br><b>Navigate</b> <code>view front</code> · <code>top</code> · <code>iso</code> · <code>fit drawing</code> · <code>pan dx dy</code> · <code>zoom 1.5</code> · "
            "<code>orbit 15 10</code><br><b>Model</b> <code>cube([40,25,5]);</code> · <code>script</code> · <code>edit</code> · <code>macros</code> · <code>macro name width=50</code>"
            "<br>↑ and ↓ recall what you entered. Tab completes a word. Pick types a place on the drawing.");
        reference_->setObjectName("cad-reference");
        reference_->setWordWrap(true);
        reference_->hide();
        column->addWidget(reference_);
        picker_ = std::make_unique<PointPicker>(editor, line_);
        picker_->done = [this] { pick_->setChecked(false); };
        QObject::connect(pick_, &QToolButton::toggled, this, [this](bool on) {
            Canvas &canvas = editor_.canvas();
            if (on) canvas.set_tool(picker_.get());
            else if (canvas.tool() == picker_.get()) canvas.set_tool(nullptr);
        });
        QObject::connect(help_, &QToolButton::toggled, reference_, &QWidget::setVisible);
        QObject::connect(line_, &QLineEdit::returnPressed, this, [this] { enter(); });
        line_->left = [this] { help_->setChecked(false); };
        QObject::connect(&editor, &Editor::document_replaced, this, [this] {
            line_->clear();
            tell(result_, "", false);
        });
    }
    void focus() {
        line_->setFocus();
        line_->selectAll();
    }
    void say(const QString &message, bool error) { tell(result_, message, error); }
    QSize minimumSizeHint() const override { return {230, QWidget::minimumSizeHint().height()}; }

    void enter() {
        const QString typed = line_->text().trimmed();
        if (typed.isEmpty() || running_) return;
        line_->entered(typed);
        if (typed.compare("help", Qt::CaseInsensitive) == 0) {
            help_->setChecked(true);
            line_->clear();
            return tell(result_, "Command reference opened.", false);
        }
        running_ = true;
        line_->setReadOnly(true);
        QPointer<CommandBar> alive(this);
        inside(editor_).scripts->execute(typed, [alive](const QString &message, bool error) {
            if (!alive) return;
            alive->running_ = false;
            alive->line_->setReadOnly(false);
            if (!error) alive->line_->clear();
            tell(alive->result_, message, error);
        });
    }

protected:
    // The line keeps its room beside a narrow drawing; what gives way is in the Tools menu too.
    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        int room = width() - 150;
        for (QWidget *each : std::initializer_list<QWidget *>{run_, help_, script_, macros_, pick_, label_}) {
            room -= each->sizeHint().width() + 4;
            each->setVisible(room >= 0);
        }
    }

private:
    Editor &editor_;
    CommandLine *line_;
    QLabel *label_;
    QPushButton *run_, *script_, *macros_;
    QToolButton *pick_, *help_;
    QLabel *result_, *reference_;
    std::unique_ptr<PointPicker> picker_;
    bool running_ = false;
};

// ---- what the rest of the program calls -----------------------------------------------------------------------

namespace {

ScriptEditor &script_editor(Editor &editor) {
    Inside &in = inside(editor);
    if (!in.script) {
        in.script = new ScriptEditor(editor);
        in.script->said_ = [&editor](const QString &message, bool error) { inside(editor).bar->say(message, error); };
    }
    return *in.script;
}

}  // namespace

void run_cad_command(Editor &editor, const QString &line, const Told &told) {
    inside(editor).scripts->execute(line, [&editor, told](const QString &message, bool error) {
        inside(editor).bar->say(message, error);
        if (told) told(message, error);
    });
}
void open_cad_script(Editor &editor, bool chosen) { script_editor(editor).open_chosen(chosen); }
void open_cad_script_file(Editor &editor, const QString &file) { script_editor(editor).load(file); }
void run_macro(Editor &editor, const Json &macro, const Told &told) { inside(editor).scripts->run(macro, told); }

void focus_command(Editor &editor) {
    if (!pendant_has_keys(editor)) inside(editor).bar->focus();
}

void add_commands(Editor &editor) {
    Inside &in = inside(editor);
    in.scripts = new Scripts(editor);
    in.bar = new CommandBar(editor);
    // Over the drawing, in the column that holds it.
    if (auto *column = qobject_cast<QBoxLayout *>(editor.canvas().parentWidget()->layout())) column->insertWidget(0, in.bar);
    QAction *line = editor.add_action("Tools", "command_line", "&Command line", QKeySequence("/"), [&editor] { focus_command(editor); });
    line->setShortcuts({QKeySequence("/"), QKeySequence("Ctrl+Shift+K")});
    editor.add_action("Tools", "cad_script", "CAD &script…", QKeySequence(), [&editor] { open_cad_script(editor); });
    editor.add_import("CAD script", {"*.scad"}, [&editor](const QString &file) { open_cad_script_file(editor, file); });
    editor.add_draft([&editor] {
        const ScriptEditor *script = inside(editor).script;
        return QString(script && script->edited() ? "The CAD script" : "");
    });
}

}  // namespace desktop
}  // namespace kerfkite
