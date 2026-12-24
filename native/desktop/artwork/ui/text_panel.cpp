#include "text_panel.hpp"

#include <QBoxLayout>
#include <QFormLayout>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <cmath>

#include "../../form.hpp"
#include "../core/labels.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

namespace {

const char *const kCurveHint =
    "Ends stay at the text baseline start and finish. Drag either orange handle or enter its coordinates. Custom curves warp outlines along their normals; tight "
    "curves can overlap lettering. Apply edits with Add text or Replace selected text.";

// A field keeps the number a project gave it, to its last digit, until it is changed.
void set_exact(QDoubleSpinBox *box, const Json &given) {
    const double value = number_in(given);
    if (!std::isfinite(value)) return;
    box->setValue(value);
    box->setProperty("given", value);
    box->setProperty("shown", box->value());
}
double exact(const QDoubleSpinBox *box) {
    const QVariant given = box->property("given");
    return given.isValid() && box->value() == box->property("shown").toDouble() ? given.toDouble() : box->value();
}

}  // namespace

// ---- the baseline ---------------------------------------------------------------------------------------------

BaselineView::BaselineView(QWidget *parent) : QWidget(parent) {
    setObjectName("textBezierPreview");
    setAccessibleName("Text baseline preview; drag either orange control point");
    setMinimumHeight(150);
}

void BaselineView::show_line(const Baseline &line, double width) {
    line_ = line;
    width_ = width;
    if (!held_) {
        Box box = line.box();
        for (const Point &p : line.points) box = {std::min(box[0], p[0]), std::min(box[1], p[1]), std::max(box[2], p[0]), std::max(box[3], p[1])};
        const double pad = std::max(2.0, width * .08);
        view_ = QRectF(box[0] - pad, box[1] - pad, box[2] - box[0] + 2 * pad, std::max(4.0, box[3] - box[1]) + 2 * pad);
    }
    update();
}

void BaselineView::clear() {
    width_ = 0;
    update();
}

QPointF BaselineView::to_screen(const Point &p) const {
    const double scale = std::min(width() / view_.width(), height() / view_.height());
    return {width() / 2.0 + (p[0] - view_.center().x()) * scale, height() / 2.0 - (p[1] - view_.center().y()) * scale};
}

QPointF BaselineView::handle(int which) const { return to_screen(line_.points[static_cast<size_t>(which)]); }

void BaselineView::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.fillRect(rect(), QColor("#eef4f5"));
    if (!(width_ > 0)) return;
    painter.setRenderHint(QPainter::Antialiasing);
    QPointF at[4];
    for (int i = 0; i < 4; ++i) at[i] = handle(i);
    painter.setPen(QPen(QColor("#718893"), 1, Qt::DashLine));
    painter.drawPolyline(at, 4);
    QPainterPath curve(at[0]);
    curve.cubicTo(at[1], at[2], at[3]);
    painter.setPen(QPen(QColor("#176a9a"), 2));
    painter.drawPath(curve);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#c77829"));
    for (const int i : {1, 2}) painter.drawEllipse(at[i], 6, 6);
}

void BaselineView::mousePressEvent(QMouseEvent *event) {
    if (!(width_ > 0) || event->button() != Qt::LeftButton) return;
    for (const int i : {2, 1})
        if (QLineF(event->position(), handle(i)).length() <= 10) held_ = i;
}

void BaselineView::mouseMoveEvent(QMouseEvent *event) {
    if (!held_) return;
    const double scale = std::min(width() / view_.width(), height() / view_.height());
    const double x = view_.center().x() + (event->position().x() - width() / 2.0) / scale, y = view_.center().y() - (event->position().y() - height() / 2.0) / scale;
    emit dragged(held_, std::max(-100.0, std::min(200.0, x / width_ * 100)), std::max(-2000.0, std::min(2000.0, y)));
}

void BaselineView::mouseReleaseEvent(QMouseEvent *) {
    if (!held_) return;
    held_ = 0;
    if (width_ > 0) show_line(Baseline(line_), width_);  // the whole curve in view again
}

// ---- lettering -----------------------------------------------------------------------------------------------

TextPanel::TextPanel(Editor &editor) : editor_(editor) {
    setObjectName("textPanel");
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(4, 0, 4, 4);
    auto *fields = new Fields;
    column->addWidget(fields);
    fields->add("Text", words_ = new QLineEdit);
    words_->setObjectName("textValue");
    words_->setMaxLength(120);
    fields->add("Font", font_ = choice_field("textFont", {}));
    column->addWidget(browse_ = push("chooseLocalFont", "Browse installed fonts", this, [this] {
                        faces_->clear();
                        faces_->addItem("Select an installed face");
                        const auto all = Fonts::installed();
                        if (all.empty()) return editor_.say("No installed fonts are available. You can import a TTF or OTF file.", true);
                        for (const auto &face : all) faces_->addItem((face.first + " " + face.second).trimmed(), QStringList{face.first, face.second});
                        faces_->show();
                    }));
    column->addWidget(faces_ = choice_field("localFontList", {}));
    faces_->setAccessibleName("Installed face");
    faces_->hide();
    column->addWidget(push("loadFont", "Import TTF / OTF font…", this, [this] {
        const QString file = ask_open(editor_, "Import a font", "Fonts (*.ttf *.otf)");
        if (!file.isEmpty()) add_font_file(file);
    }));
    auto *sizes = new Fields;
    column->addWidget(sizes);
    sizes->add("Size", number("textSize", 1, 200, 15, 2, 1, "mm"));
    sizes->add("Spacing", number("textSpacing", -50, 50, 0, 2, .1, "mm"));
    sizes->add("Layout", layout_ = choice_field("textLayout", {{"straight", "Straight"}, {"vertical", "Text down"}, {"bezier", "Bézier baseline"}}));
    sizes->add("Curve rise", number("textCurve", -2000, 2000, 10, 2, 1, "mm"));
    column->addWidget(curve_ = new QWidget);
    curve_->setObjectName("textBezierControls");
    sizes = new Fields;
    column->addWidget(sizes);
    sizes->add("Page rotation", number("textRotation", -3600, 3600, 0, 2, 5, "°"));
    sizes->add("Y-axis rotation", number("textTilt", -80, 80, 0, 2, 1, "°"));
    sizes->add("Shallowest depth", number("textDepth", .01, 50, 1, 2, .1, "mm"));

    auto *curve = new QVBoxLayout(curve_);
    curve->setContentsMargins(0, 0, 0, 0);
    auto *points = new Fields;
    curve->addWidget(points);
    points->add("Bezier controls", mode_ = choice_field("textBezierMode", {{"symmetric", "Symmetric · use curve rise"}, {"custom", "Custom · independent control points"}}));
    points->add("Control 1 X, of text width", number("textBezierC1X", -100, 200, 100.0 / 3, 2, .1, "%"));
    points->add("Control 1 Y", number("textBezierC1Y", -2000, 2000, 10, 2, .1, "mm"));
    points->add("Control 2 X, of text width", number("textBezierC2X", -100, 200, 200.0 / 3, 2, .1, "%"));
    points->add("Control 2 Y", number("textBezierC2Y", -2000, 2000, 10, 2, .1, "mm"));
    curve->addWidget(push("textBezierReset", "Copy symmetric rise into custom controls", this, [this] {
        copy_symmetric();
        refresh();
    }));
    curve->addWidget(view_ = new BaselineView);
    curve->addWidget(curve_hint_ = hint(kCurveHint));
    curve_hint_->setObjectName("textBezierHint");

    column->addWidget(hint("The lower left corner of the text goes to the Design X and Y."));
    const auto button = [&](const char *name, const QString &label, const std::function<void()> &run) { column->addWidget(push(name, label, this, run)); };
    button("addText", "Add text as paths", [this] { add(); });
    button("editText", "Load selected text settings", [this] { load_selected(); });
    button("replaceText", "Replace selected text", [this] { replace_selected(); });
    button("export3D", "Export XYZ paths…", [this] {
        const QString file = ask_save(editor_, "Export XYZ paths", "design.paths3d.json", "XYZ paths (*.json)");
        if (!file.isEmpty()) export_xyz(file);
    });
    button("extrudeText", "Export selected as solid STL…", [this] {
        const QString file = ask_save(editor_, "Export selected as solid STL", "artwork-solid.stl", "STL solids (*.stl)");
        if (!file.isEmpty()) export_solid(file);
    });
    button("raisedText", "Raised text/artwork relief", [this] { relief("raised"); });
    button("recessedText", "Recessed text/artwork relief", [this] { relief("recessed"); });
    column->addWidget(
        hint("Router mode follows the font outline at its assigned depth. Y rotation creates varying Z depths. Use the V-carve operation for V-bit lettering, or the "
             "raised/recessed buttons for a filled relief. Solid STL export uses the selected depth as extrusion height."));

    const auto changed = [this] {
        if (!showing_) refresh();
    };
    list_fonts("Lora");
    show_settings(text_defaults());
    connect(words_, &QLineEdit::textChanged, this, changed);
    for (QComboBox *box : {font_, layout_, mode_}) connect(box, &QComboBox::currentIndexChanged, this, changed);
    for (const auto &each : numbers_) connect(each.second, &QDoubleSpinBox::valueChanged, this, changed);
    connect(faces_, &QComboBox::activated, this, [this](int index) {
        const QStringList face = faces_->itemData(index).toStringList();
        if (face.size() == 2) add_installed_font(face[0], face[1]);
    });
    connect(view_, &BaselineView::dragged, this, [this](int which, double percent, double height) {
        if (mode_->currentData() != "custom") copy_symmetric();
        const std::string control = "textBezierC" + std::to_string(which);
        numbers_[control + "X"]->setValue(percent);
        numbers_[control + "Y"]->setValue(height);
    });
}

QDoubleSpinBox *TextPanel::number(const char *name, double low, double high, double value, int decimals, double step, const char *unit) {
    return numbers_[name] = number_field(name, low, high, value, decimals, step, unit);
}

void TextPanel::list_fonts(const QString &chosen) {
    showing_ = true;
    font_->clear();
    for (const QString &name : fonts_.names()) font_->addItem(name, name);
    font_->setCurrentIndex(font_->findData(chosen));
    showing_ = false;
}

Json TextPanel::settings() const {
    Json out = Json::object();
    out["textValue"] = text(words_->text());
    out["textFont"] = text(font_->currentData().toString());
    out["textLayout"] = text(layout_->currentData().toString());
    out["textBezierMode"] = text(mode_->currentData().toString());
    for (const auto &each : numbers_) out[each.first] = number_text(exact(each.second));
    return out;
}

void TextPanel::show_settings(const Json &given) {
    showing_ = true;
    mode_->setCurrentIndex(0);
    if (given.contains("textValue")) words_->setText(text(string_of(given, "textValue")));
    // A font this computer has not loaded leaves the choice empty: the operator chooses it, or another.
    for (const auto &[name, box] : {std::pair<const char *, QComboBox *>{"textFont", font_}, {"textLayout", layout_}, {"textBezierMode", mode_}})
        if (given.contains(name)) box->setCurrentIndex(box->findData(text(string_of(given, name))));
    for (const auto &each : numbers_)
        if (given.contains(each.first)) set_exact(each.second, given.at(each.first));
    showing_ = false;
    refresh();
}

void TextPanel::copy_symmetric() {
    showing_ = true;
    const double rise = exact(numbers_["textCurve"]);
    set_exact(numbers_["textBezierC1X"], Json(100.0 / 3));
    set_exact(numbers_["textBezierC2X"], Json(200.0 / 3));
    set_exact(numbers_["textBezierC1Y"], Json(rise));
    set_exact(numbers_["textBezierC2Y"], Json(rise));
    mode_->setCurrentIndex(mode_->findData("custom"));
    showing_ = false;
}

void TextPanel::refresh() {
    const bool curved = layout_->currentData() == "bezier", custom = mode_->currentData() == "custom";
    curve_->setVisible(curved);
    numbers_["textCurve"]->setEnabled(!custom);
    for (const char *name : {"textBezierC1X", "textBezierC1Y", "textBezierC2X", "textBezierC2Y"}) numbers_[name]->setEnabled(custom);
    if (curved) {
        try {
            const Outlines plain = letters(text(words_->text()), fonts_.face(font_->currentData().toString()), exact(numbers_["textSize"]), exact(numbers_["textSpacing"]));
            if (plain.empty()) throw ValueError("Enter text for a baseline preview");
            const Box box = extent(plain);
            const double width = box[2] - box[0];
            view_->show_line(baseline(width, baseline_options(settings())), width);
            curve_hint_->setText("Baseline span " + QString::number(width, 'f', 2) +
                                 " mm. Ends stay at the text start/finish; drag orange handles or enter values. Tight/reversing curves can overlap lettering. Add or Replace "
                                 "applies the changes.");
        } catch (const std::exception &e) {
            view_->clear();
            curve_hint_->setText(e.what());
        }
    }
    emit edited();
}

Json TextPanel::object(const std::string &words, double x, double y) {
    Json all = settings();
    all["textValue"] = words;
    return text_object(all, fonts_.face(font_->currentData().toString()), x, y, editor_.document().number("width"), editor_.document().number("height"));
}

const Json &TextPanel::selected_object() const {
    if (editor_.selected() < 0) throw ValueError("Select an object");
    return editor_.document().objects().at(static_cast<size_t>(editor_.selected()));
}

void TextPanel::add() {
    const bool done = editor_.act([this] {
        const Frame place = frame(editor_);
        add_objects(editor_, {object(text(words_->text()), place.x, place.y)});
    });
    if (done) editor_.say("Text added.");
}

void TextPanel::load_selected() {
    try {
        const int index = editor_.selected();
        if (index < 0 || !selected_object().contains("textOptions")) throw ValueError("Select a text object");
        const Json given = selected_object().at("textOptions");
        show_settings(given);
        const Box box = editor_.document().bounds(static_cast<size_t>(index));
        move_frame(editor_, box[0], box[1]);
        if (!given.contains("textBezierMode")) {  // from before the custom curves
            copy_symmetric();
            mode_->setCurrentIndex(mode_->findData("symmetric"));
        }
        if (font_->currentIndex() < 0) editor_.say("Text settings loaded. Its font, " + text(string_of(given, "textFont")) + ", is not loaded here: choose or import it, then use Replace selected text.");
        else editor_.say("Text settings loaded. Use Replace selected text to apply edits.");
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
}

void TextPanel::replace_selected() {
    const bool done = editor_.act([this] {
        const int index = editor_.selected();
        if (index < 0 || !selected_object().contains("textOptions")) throw ValueError("Select a text object");
        const Frame place = frame(editor_);
        const Json made = object(text(words_->text()), place.x, place.y);
        editor_.document().edit([&](Document::Parts &parts) {
            Json &object = parts.objects.at(static_cast<size_t>(index));
            const bool named = object.at("name").get<std::string>().compare(0, 8, "Text \xc2\xb7 ") != 0;  // by the operator
            for (const auto &item : made.items())
                if (!named || item.key() != "name") object[item.key()] = item.value();
        });
    });
    if (done) editor_.say("Selected text updated.");
}

void TextPanel::add_font_file(const QString &file) {
    try {
        list_fonts(fonts_.add_file(file));
        refresh();
        editor_.say("Font loaded for this session: " + font_->currentText());
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
}

void TextPanel::add_installed_font(const QString &family, const QString &style) {
    try {
        list_fonts(fonts_.add_installed(family, style));
        refresh();
        editor_.say("Font loaded for this session: " + font_->currentText());
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
}

void TextPanel::export_xyz(const QString &file) {
    try {
        const double depth = editor_.document().number("depth");
        Json paths = Json::array();
        for (const Json &object : editor_.document().objects())
            for (size_t i = 0; i < object.at("paths").size(); ++i) {
                const Json &path = object.at("paths").at(i);
                Json line = Json::array();
                for (size_t k = 0; k < path.size(); ++k)
                    line.push_back(Json::array({path.at(k).at(0), path.at(k).at(1), object.contains("depths") ? object.at("depths").at(i).at(k) : Json(-depth)}));
                paths.push_back(std::move(line));
            }
        if (paths.empty()) throw ValueError("Add artwork first");
        Json out = Json::object();
        out["format"] = "pi-cnc-paths3d/1";
        out["units"] = "mm";
        out["paths"] = std::move(paths);
        write_file(file, out.dump());
        editor_.say("XYZ paths exported.");
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
}

void TextPanel::export_solid(const QString &file) {
    try {
        Json data = Json::object();
        data["paths"] = selected_object().at("paths");
        data["height"] = exact(numbers_["textDepth"]);
        editor_.say("Building the solid…");
        editor_.workstation().ask("POST", "/api/extrude", std::move(data), [this, file](const Json &answer) {
            if (!answer.contains("stl")) return editor_.say(text(string_of(answer, "error")), true);
            try {
                write_file(file, answer.at("stl").get<std::string>());
                editor_.say("Exported solid extrusion · " + QString::number(static_cast<long long>(number_of(answer, "triangles"))) + " triangles");
            } catch (const std::exception &e) {
                editor_.say(e.what(), true);
            }
        });
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
}

void TextPanel::relief(const char *kind) {
    try {
        const double resolution = field_number(editor_, "reliefResolution", 64);
        if (resolution != std::floor(resolution) || resolution < 16 || resolution > 128) throw ValueError("Artwork relief resolution must be 16\xe2\x80\x93" "128");
        const size_t index = static_cast<size_t>(std::max(0, editor_.selected()));
        const Json object = selected_object();
        const Document &document = editor_.document();
        const Box box = document.bounds(index);
        const double tool = document.number("tool_diameter"), x = std::max(0.0, box[0] - tool), y = std::max(0.0, box[1] - tool);
        Json data = Json::object();
        data["paths"] = object.at("paths");
        data["kind"] = kind;
        data["x"] = x;
        data["y"] = y;
        data["width"] = box[2] - x + tool;
        data["height"] = box[3] - y + tool;
        data["depth"] = exact(numbers_["textDepth"]);
        data["tool_diameter"] = tool;
        data["tool_shape"] = text(field_choice(editor_, "reliefTool", "ball"));
        data["stepover"] = document.number("stepover");
        data["resolution"] = static_cast<int>(resolution);
        const unsigned long long revision = document.revision();
        editor_.say("Calculating cutter contact…");
        const std::string name = std::string(kind) + " relief \xc2\xb7 " + string_of(object, "name");
        editor_.workstation().ask("POST", "/api/artwork-relief", std::move(data), [this, index, revision, name](const Json &answer) {
            if (!answer.contains("path_depths")) return editor_.say(text(string_of(answer, "error")), true);
            if (revision != editor_.document().revision()) return editor_.say("The drawing changed meanwhile. Make the relief again.", true);
            const std::string layer = editor_.document().active_layer();
            const bool done = editor_.act([&] {
                check_in_bed(editor_, outlines_of(answer.at("paths")));
                editor_.document().edit([&](Document::Parts &parts) {
                    Json made = Json::object(), next = Json::array();
                    made["name"] = name;
                    made["designLayerId"] = layer;
                    made["paths"] = answer.at("paths");
                    made["depths"] = answer.at("path_depths");
                    if (answer.contains("surface")) made["surface"] = answer.at("surface");
                    for (size_t i = 0; i < parts.objects.size(); ++i)
                        if (i != index) next.push_back(parts.objects.at(i));
                    next.push_back(std::move(made));
                    parts.objects = std::move(next);
                    parts.settings["mode"] = "router";
                    parts.settings["operation"] = "line";
                });
                editor_.select({editor_.document().objects().size() - 1});
            });
            if (!done) return;
            std::string words = "Relief added.";
            if (answer.contains("warnings"))
                for (const Json &warning : answer.at("warnings")) words += " " + warning.get<std::string>();
            editor_.say(text(words));
        });
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
}

// ---- production labels ----------------------------------------------------------------------------------------

LabelsPanel::LabelsPanel(Editor &editor, TextPanel &text_panel) : editor_(editor), text_(text_panel) {
    setObjectName("seriesLabels");
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(4, 0, 4, 4);
    const auto number = [this](const char *name, double low, double high, double value, int decimals, double step, const char *unit = "") {
        return numbers_[name] = number_field((std::string("label-") + name).c_str(), low, high, value, decimals, step, unit);
    };
    auto *fields = new Fields;
    column->addWidget(fields);
    fields->add("Label format", kind_ = choice_field("label-kind", {{"text", "Engraved text"}, {"qr", "QR code"}, {"barcode", "Code 39 barcode"}}));
    fields->add("Label content", pattern_ = new QLineEdit("PART-{n}"));
    pattern_->setObjectName("label-pattern");
    pattern_->setMaxLength(120);
    column->addWidget(hint("Use {n} for a serial number. The first label starts at the Design X and Y position."));
    column->addWidget(fields = new Fields);
    fields->add("Number of labels", number("count", 1, 100, 1, 0, 1));
    fields->add("Labels per row", number("columns", 1, 100, 1, 0, 1));
    fields->add("First number", number("start", 0, 99999999, 1, 0, 1));
    fields->add("Increment", number("increment", 1, 99999999, 1, 0, 1));
    fields->add("Minimum digits", number("digits", 1, 8, 3, 0, 1));
    fields->add("Gap between labels", number("gap", 0, 200, 3, 2, .1, "mm"));
    auto *symbol = new Fields;
    column->addWidget(symbol_ = symbol);
    symbol_->setObjectName("label-symbol-settings");
    symbol->add("Module width", number("unit", .1, 5, .8, 3, .1, "mm"));
    symbol->add("Engraving line spacing", number("spacing", .025, 2.5, .2, 3, .025, "mm"));
    auto *bar = new Fields;
    column->addWidget(bar_ = bar);
    bar->add("Bar height", number("height", 1, 100, 12, 2, 1, "mm"));
    column->addWidget(proof_ = new Proof("label-proof", "First label preview", 110));
    column->addWidget(summary_ = hint(QString()));
    summary_->setObjectName("label-summary");
    column->addWidget(push("label-add", "Insert labels", this, [this] { insert(); }));
    connect(kind_, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
    connect(pattern_, &QLineEdit::textChanged, this, [this] { refresh(); });
    for (const auto &each : numbers_) connect(each.second, &QDoubleSpinBox::valueChanged, this, [this] { refresh(); });
    connect(&text_, &TextPanel::edited, this, [this] { refresh(); });
    refresh();
}

double LabelsPanel::number(const char *name) const { return numbers_.at(name)->value(); }

std::vector<std::string> LabelsPanel::values() const { return sequence(text(pattern_->text()), number("count"), number("start"), number("increment"), number("digits")); }

void LabelsPanel::refresh() {
    const QString kind = kind_->currentData().toString();
    symbol_->setVisible(kind != "text");
    bar_->setVisible(kind == "barcode");
    try {
        const std::vector<std::string> items = values();
        QPainterPath path;
        if (kind == "text") {
            path = drawn(outlines_of(text_.object(items.front(), 0, 0).at("paths")));
            path = QTransform::fromScale(1, -1).map(path);
            const QRectF box = path.boundingRect();
            const double margin = std::max(box.height() * .12, .25);
            proof_->show_outline(path, box.adjusted(-margin, -margin, margin, margin), false);
        } else {
            if (kind == "barcode")
                for (const std::string &item : items) code39(item);
            const Symbol symbol = kind == "qr" ? qr_symbol(items.front()) : code39(items.front());
            const double height = kind == "qr" ? 1 : number("height") / number("unit");
            for (size_t y = 0; y < symbol.rows.size(); ++y)
                for (size_t x = 0; x < symbol.rows[y].size(); ++x)
                    if (symbol.rows[y][x]) path.addRect(static_cast<double>(x) + symbol.quiet_x, symbol.quiet_y + static_cast<double>(y) * height, 1, height);
            proof_->show_outline(path, QRectF(0, 0, static_cast<double>(symbol.rows[0].size()) + 2 * symbol.quiet_x, static_cast<double>(symbol.rows.size()) * height + 2 * symbol.quiet_y), true);
        }
        const std::string all = items.size() == 1 ? items.front() : items.front() + " \xe2\x80\xa6 " + items.back();
        summary_->setText(text(all + " \xc2\xb7 " + (kind == "text" ? "Uses the selected text font and layout." : "Use a line engraving operation. Keep the margin around each code clear.")));
    } catch (const std::exception &e) {
        proof_->clear();
        summary_->setText(e.what());
    }
}

void LabelsPanel::insert() {
    size_t count = 0;
    const bool done = editor_.act([&] {
        const QString kind = kind_->currentData().toString();
        const int columns = static_cast<int>(number("columns"));
        const double gap = number("gap"), bed_width = editor_.document().number("width"), bed_height = editor_.document().number("height");
        const Frame start = frame(editor_);
        if (start.x < 0 || start.y < 0) throw ValueError("Check grid columns, spacing and Design X/Y.");
        double x = start.x, y = start.y, row_height = 0, taken = 0;
        for (const Json &object : editor_.document().objects()) taken += static_cast<double>(object.at("paths").size());
        std::vector<Json> batch;
        for (const std::string &value : values()) {
            if (!batch.empty() && static_cast<int>(batch.size()) % columns == 0) {
                x = start.x;
                y += row_height + gap;
                row_height = 0;
            }
            Json item;
            double width = 0, height = 0;
            if (kind == "text") {
                item = text_.object(value, x, y);
                const Box box = extent(outlines_of(item.at("paths")));
                width = box[2] - box[0];
                height = box[3] - box[1];
            } else {
                const Engraving made = engrave(kind == "qr" ? qr_symbol(value) : code39(value), number("unit"), number("spacing"), number("height"), x, y, 3000 - taken);
                width = made.width;
                height = made.height;
                item = Json::object();
                item["name"] = (kind == "qr" ? "QR \xc2\xb7 " : "Code 39 \xc2\xb7 ") + value;
                item["paths"] = to_json(made.paths);
                item["operationSettings"] = Json::object();
                item["operationSettings"]["operation"] = "line";
            }
            if (x + width > bed_width + 1e-8 || y + height > bed_height + 1e-8) throw ValueError("The labels and their margins do not fit on the work area.");
            taken += static_cast<double>(item.at("paths").size());
            batch.push_back(std::move(item));
            x += width + gap;
            row_height = std::max(row_height, height);
        }
        check_room(editor_, batch, "The series exceeds the project path or point limit. Use a smaller batch.");
        count = batch.size();
        add_objects(editor_, std::move(batch));
    });
    if (done) editor_.say(QString("Inserted %1 label%2.").arg(count).arg(count == 1 ? "" : "s"));
}

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite
