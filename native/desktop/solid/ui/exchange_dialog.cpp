// Surfaces and STEP: the project's surface patches, its imported STEP document and the part itself, seen and exchanged
// as geometry.
#include <QBoxLayout>
#include <QDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <cmath>

#include "../../form.hpp"
#include "../core/exchange.hpp"
#include "../core/model.hpp"
#include "modeller.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

namespace {

// A surface with its control net; a click near a control point chooses it.
class NetView : public View3D {
public:
    std::vector<QVector3D> poles;
    int columns = 1, chosen = -1;
    std::function<void(int)> choose;

protected:
    void paintEvent(QPaintEvent *event) override {
        View3D::paintEvent(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        for (size_t i = 0; i < poles.size(); ++i) {
            const bool now = static_cast<int>(i) == chosen;
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(now ? "#ff9e45" : "#ffedc3"));
            painter.drawEllipse(to_screen(poles[i]), now ? 6.0 : 3.5, now ? 6.0 : 3.5);
        }
    }
    void mousePressEvent(QMouseEvent *event) override {
        from_ = event->position();
        View3D::mousePressEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        View3D::mouseReleaseEvent(event);
        if (event->button() != Qt::LeftButton || QLineF(from_, event->position()).length() >= 4) return;
        double nearest = 15;
        int found = -1;
        for (size_t i = 0; i < poles.size(); ++i) {
            const double away = QLineF(to_screen(poles[i]), event->position()).length();
            if (away < nearest) nearest = away, found = static_cast<int>(i);
        }
        if (found >= 0) choose(found);
    }

private:
    QPointF from_;
};

// The trim loops, drawn on the unit square of the surface.
class LoopPad : public QWidget {
public:
    LoopPad() {
        setObjectName("outline-pad");
        setAccessibleName("UV trim drawing. Click to add a point, or enter coordinates below.");
        setMinimumSize(300, 300);
    }
    Json rings;
    size_t active = 0, patches = 1;
    bool along_u = true;
    std::function<void(P2)> add;
    QPointF to_screen(double u, double v) const { return {margin() + u * side(), margin() + (1 - v) * side()}; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(QRectF(margin(), margin(), side(), side()), QColor("#e3edeb"));
        painter.setPen(QPen(QColor("#b6c7c3"), 1));
        for (int n = 0; n <= 10; ++n) {
            painter.drawLine(to_screen(n / 10.0, 0), to_screen(n / 10.0, 1));
            painter.drawLine(to_screen(0, n / 10.0), to_screen(1, n / 10.0));
        }
        painter.setPen(QPen(QColor("#52676a"), 2, Qt::DashLine));
        for (size_t i = 1; i < patches; ++i) {
            const double at = static_cast<double>(i) / static_cast<double>(patches);
            along_u ? painter.drawLine(to_screen(at, 0), to_screen(at, 1)) : painter.drawLine(to_screen(0, at), to_screen(1, at));
        }
        for (size_t i = 0; i < rings.size(); ++i) {
            const QColor color(i == active ? "#934312" : "#244a51");
            QPolygonF line;
            for (const Json &p : rings.at(i)) line << to_screen(p.at(0).get<double>(), p.at(1).get<double>());
            painter.setPen(QPen(color, 2));
            painter.setBrush(Qt::NoBrush);
            painter.drawPolygon(line);
            painter.setBrush(color);
            for (const QPointF &p : line) painter.drawEllipse(p, 3, 3);
        }
    }
    void mousePressEvent(QMouseEvent *event) override {
        const auto unit = [](double x) { return std::max(0.0, std::min(1.0, std::round(x * 10000) / 10000)); };
        add({unit((event->position().x() - margin()) / side()), unit(1 - (event->position().y() - margin()) / side())});
    }

private:
    double margin() const { return 8; }
    double side() const { return std::min(width(), height()) - 2 * margin(); }
};

class ExchangeDialog : public QDialog {
public:
    explicit ExchangeDialog(Editor &editor) : QDialog(editor.window()), editor_(editor), modeller_(Modeller::of(editor)), view_(new NetView) {
        setObjectName("exchange-dialog");
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle("Surfaces and STEP");
        open_at(this, 1060, 720);
        auto *row = new QHBoxLayout(this);
        auto *left = new QVBoxLayout;
        row->addLayout(left, 1);
        kind_ = named(choice_field("exchange-kind", {{"surface", "Editable surface patches"}, {"reference", "Imported STEP"}, {"part", "Current solid part"}}),
                      "Geometry");
        left->addWidget(kind_);
        view_->setObjectName("exchange-canvas");
        view_->setAccessibleName("Geometry preview. Drag or use the arrow keys to turn. Click a control point to edit it.");
        left->addWidget(view_, 1);
        left->addWidget(lesson_ = lesson_box());
        left->addWidget(status_ = new QLabel);
        status_->setObjectName("exchange-status");
        status_->setWordWrap(true);
        status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto *right = new QVBoxLayout;
        row->addLayout(right);
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setFixedWidth(380);
        right->addWidget(scroll, 1);
        net_ = new QWidget;
        auto *column = new QVBoxLayout(net_);
        column->setContentsMargins(4, 0, 4, 0);
        column->addWidget(sheet_ = sheet_box());
        column->addWidget(point_box());
        column->addStretch(1);
        scroll->setWidget(net_);
        auto *grid = new QGridLayout;
        right->addLayout(grid);
        grid->addWidget(import_ = push("exchange-import", QString::fromUtf8("Import STEP\xe2\x80\xa6"), this, [this] {
            QString file;
            if (asked([&] { file = QFileDialog::getOpenFileName(this, "Import STEP", QString(), "STEP (*.step *.stp)"); }) && !file.isEmpty()) import(file);
        }), 0, 0);
        grid->addWidget(export_ = push("exchange-export", QString::fromUtf8("Export STEP\xe2\x80\xa6"), this, [this] {
            QString chosen;
            if (asked([&] { save_file(editor_, kind() + "-geometry.step", "STEP (*.step *.stp)", [&](const QString &file) { chosen = file; }); }) && !chosen.isEmpty()) write(chosen);
        }), 0, 1);
        grid->addWidget(add_ = push("exchange-add", "Add STEP to part", this, [this] { add_to_part(); }), 1, 0);
        grid->addWidget(relief_ = push("exchange-relief", "Prepare router relief", this, [this] { prepare_relief(); }), 1, 1);
        grid->addWidget(push("exchange-close", "Close", this, [this] { close(); }), 2, 1);

        connect(kind_, &QComboBox::activated, this, [this] { build(); });
        connect(&editor_, &Editor::document_replaced, this, [this] { leave(); });
        view_->choose = [this](int i) {
            if (kind() != "surface") return;
            selected_ = i;
            fields();
        };
        const Json saved = editor.document().extra("cadExchange");
        try {
            held_ = read_exchange(&saved);
            kind_->setCurrentIndex(member(held_, "reference") ? 1 : 0);
        } catch (const std::exception &) {
            valid_ = false;
            held_ = read_exchange(nullptr);
        }
        build();
    }

    void import(const QString &file) {
        std::string bytes;
        try {
            if (QFileInfo(file).size() > static_cast<qint64>(kStepBytes)) throw std::runtime_error("Choose a STEP file up to 1.5 MB.");
            bytes = base64(read_file(file, static_cast<qint64>(kStepBytes)));
        } catch (const std::exception &e) {
            return say(e.what());
        }
        if (!valid_ || lesson_on_) return;
        const unsigned long long ticket = ++revision_;
        const std::string name = text(QFileInfo(file).fileName());
        Json data = Json::object();
        data["content"] = bytes;
        ask(
            editor_, this, "/api/solid-cad/step/import", data,
            [=](const Json &answer) {
                if (ticket != revision_) return;
                Json reference = Json::object();
                reference["name"] = name;
                reference["content"] = bytes;
                held_["reference"] = std::move(reference);
                store();
                kind_->setCurrentIndex(1);
                built(answer);
            },
            [this](const QString &trouble) { say(trouble); });
    }

private:
    // An answer that was awaited can end this dialog while it asks something: it is closed after that. False: it is closed.
    bool asked(const std::function<void()> &question) {
        ++asking_;
        question();
        if (--asking_ || !leaving_) return true;
        close();
        return false;
    }
    void leave() {
        if (asking_) leaving_ = true;
        else close();
    }
    template <class Field> Field *named(Field *field, const QString &label) {
        field->setAccessibleName(label);
        return field;
    }
    QString kind() const { return kind_->currentData().toString(); }
    void say(const QString &words) { status_->setText(words); }
    void store() {
        editor_.act([&] { editor_.document().set_extra("cadExchange", held_); });
    }
    const Json &surface() const { return lesson_on_ ? practice_ : held_.at("surface"); }

    QWidget *lesson_box() {
        auto *made = new QWidget;
        made->setObjectName("exchange-lesson");
        auto *column = new QVBoxLayout(made);
        column->addWidget(instruction_ = new QLabel);
        instruction_->setObjectName("exchange-instruction");
        instruction_->setWordWrap(true);
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        row->addWidget(push("exchange-lesson-exit", "Exit practice", this, [this] { end_lesson(false); }));
        row->addWidget(keep_ = push("exchange-lesson-keep", "Keep practice surface", this, [this] { end_lesson(true); }));
        row->addStretch(1);
        return made;
    }

    QGroupBox *sheet_box() {
        auto *made = new QGroupBox("Patches");
        auto *grid = new QGridLayout(made);
        patches_ = named(choice_field("exchange-patch", {}), "Active patch");
        axis_ = named(choice_field("exchange-axis", {{"u", "Along U"}, {"v", "Along V"}}), "Join direction");
        continuity_ = named(choice_field("exchange-continuity", {{"position", "Position (C0)"}, {"tangent", "Match tangent (C1)"}}), "Seam with previous patch");
        grid->addWidget(new QLabel("Active patch"), 0, 0);
        grid->addWidget(patches_, 0, 1);
        grid->addWidget(new QLabel("Join direction"), 1, 0);
        grid->addWidget(axis_, 1, 1);
        grid->addWidget(join_ = push("exchange-append", "Join a new patch", this, [this] {
            attempt([&] {
                const Json next = joined(surface(), text(axis_->currentData().toString()));
                commit(next, patches_of(next) - 1, 0);
            });
        }), 2, 0);
        grid->addWidget(drop_ = push("exchange-remove", "Remove last patch", this, [this] {
            bool yes = false;
            if (!asked([&] { yes = editor_.ask_yes("Remove the last patch from this surface?"); }) || !yes) return;
            const Json next = without_last_patch(surface());
            commit(next, std::min(patch_, patches_of(next) - 1), 0);
        }), 2, 1);
        grid->addWidget(seam_ = new QLabel("Seam with previous"), 3, 0);
        grid->addWidget(continuity_, 3, 1);
        connect(patches_, &QComboBox::activated, this, [this](int i) {
            patch_ = static_cast<size_t>(i);
            selected_ = 0;
            build();
        });
        connect(continuity_, &QComboBox::activated, this,
                [this] { commit(with_continuity(surface(), patch_, text(continuity_->currentData().toString())), patch_, selected_); });
        grid->addWidget(new QLabel("Trim surface bounds"), 4, 0, 1, 2);
        static const char *names[] = {"exchange-u0", "exchange-u1", "exchange-v0", "exchange-v1"};
        static const char *labels[] = {"U start", "U end", "V start", "V end"};
        auto *bounds = new QGridLayout;
        grid->addLayout(bounds, 5, 0, 1, 2);
        for (int i = 0; i < 4; ++i) {
            bounds->addWidget(new QLabel(labels[i]), i / 2, i % 2 * 2);
            bounds->addWidget(trim_[i] = named(number_field(names[i], 0, 1, i % 2, 4, 0.05), labels[i]), i / 2, i % 2 * 2 + 1);
        }
        grid->addWidget(hint("0 to 1 spans the whole surface in each direction. Patches outside the retained bounds stay editable."), 6, 0, 1, 2);
        grid->addWidget(push("exchange-trim", "Apply trim", this, [this] {
            Json trim = Json::array();
            for (const QDoubleSpinBox *field : trim_) trim.push_back(number(field->value()));
            commit(with_trim(surface(), trim), patch_, selected_);
        }), 7, 0);
        grid->addWidget(push("exchange-untrim", "Reset bounds", this, [this] { commit(with_trim(surface(), Json()), patch_, selected_); }), 7, 1);
        grid->addWidget(push("exchange-outline", QString::fromUtf8("Draw trim outline or holes\xe2\x80\xa6"), this, [this] { open_outline(); }), 8, 0, 1, 2);
        return made;
    }

    QGroupBox *point_box() {
        auto *made = new QGroupBox("Control net");
        auto *grid = new QGridLayout(made);
        basis_ = named(choice_field("exchange-basis", {{"bezier", QString::fromUtf8("B\xc3\xa9zier")}, {"bspline", "Clamped B-spline / NURBS"}}), "Surface basis");
        degree_u_ = named(number_field("exchange-du", 1, 7, 3, 0), "U degree");
        degree_v_ = named(number_field("exchange-dv", 1, 7, 3, 0), "V degree");
        point_ = named(choice_field("exchange-point", {}), "Control point");
        grid->addWidget(new QLabel("Surface basis"), 0, 0);
        grid->addWidget(basis_, 0, 1);
        grid->addWidget(new QLabel("U and V degree"), 1, 0);
        auto *degrees = new QHBoxLayout;
        degrees->addWidget(degree_u_);
        degrees->addWidget(degree_v_);
        grid->addLayout(degrees, 1, 1);
        connect(basis_, &QComboBox::currentIndexChanged, this, [this] {
            degree_u_->setEnabled(basis_->currentIndex() == 1);
            degree_v_->setEnabled(basis_->currentIndex() == 1);
        });
        grid->addWidget(driven_ = hint("This control point follows the previous patch at the seam. Edit the previous patch to move it."), 2, 0, 1, 2);
        driven_->setObjectName("exchange-driven");
        grid->addWidget(new QLabel("Control point"), 3, 0);
        grid->addWidget(point_, 3, 1);
        connect(point_, &QComboBox::activated, this, [this](int i) {
            selected_ = i;
            fields();
        });
        static const char *names[] = {"exchange-X", "exchange-Y", "exchange-Z"};
        for (int i = 0; i < 3; ++i) {
            const QString label = QString("XYZ").mid(i, 1);
            grid->addWidget(new QLabel(label), 4 + i, 0);
            grid->addWidget(at_[i] = named(number_field(names[i], -100000, 100000, 0, 4, 1, "mm"), label), 4 + i, 1);
        }
        grid->addWidget(new QLabel("Point weight"), 7, 0);
        grid->addWidget(weight_ = named(number_field("exchange-weight", 0.001, 1000, 1, 3, 0.1), "Point weight"), 7, 1);
        grid->addWidget(apply_ = push("exchange-apply", "Apply point", this, [this] { apply_point(); }), 8, 0, 1, 2);
        const auto extend = [this](bool along_u) {
            const Json next = extended(surface(), patch_, along_u);
            if (!next.is_null()) commit(next, patch_, selected_);
        };
        grid->addWidget(row_ = push("exchange-row", "Extend U", this, [extend] { extend(true); }), 9, 0);
        grid->addWidget(column_ = push("exchange-column", "Extend V", this, [extend] { extend(false); }), 9, 1);
        grid->addWidget(guide_ = push("exchange-guide", "Practice shaping a patch", this, [this] { begin_lesson(); }), 10, 0, 1, 2);
        return made;
    }

    void attempt(const std::function<void()> &change) {
        try {
            change();
        } catch (const std::exception &e) {
            say(e.what());
        }
    }

    // ---- what is shown
    Json payload() const {
        Json out = Json::object();
        if (kind() == "surface") out["surface"] = surface();
        else if (kind() == "part") out["model"] = modeller_.model();
        else {
            if (!member(held_, "reference")) throw std::runtime_error("Choose Import STEP to load an exchange file.");
            out["content"] = held_.at("reference").at("content");
        }
        return out;
    }
    void build() {
        const unsigned long long ticket = ++revision_;
        refusal_.clear();
        current_ = Json();
        fields();
        paint();
        controls();
        if (!valid_) return say("Unsupported exchange document. Open a supported project to edit it.");
        try {
            const Json data = payload();
            say(QString::fromUtf8("Building geometry\xe2\x80\xa6"));
            const char *path = kind() == "surface" ? "/api/solid-cad/surface" : kind() == "part" ? "/api/solid-cad" : "/api/solid-cad/step/import";
            ask(
                editor_, this, path, data,
                [this, ticket](const Json &answer) {
                    if (ticket == revision_) built(answer);
                },
                [this, ticket](const QString &trouble) {
                    if (ticket == revision_) say(trouble);
                });
        } catch (const std::exception &e) {
            say(e.what());
        }
    }
    void built(const Json &answer) {
        current_ = answer;
        fields();
        paint();
        controls();
        QString words = kind() == "reference" ? text(string_of(held_.at("reference"), "name")) + QString::fromUtf8(" \xc2\xb7 ") : QString();
        words += size_text(answer, 2, false) + " mm";
        if (answer.contains("faces"))
            words += QString::fromUtf8(" \xc2\xb7 %1 faces \xc2\xb7 %2 solids").arg(number_of(answer, "faces")).arg(number_of(answer, "solids"));
        say(refusal_.isEmpty() ? words : refusal_);
        refusal_.clear();
    }
    void paint() {
        const bool net = kind() == "surface" && !current_.is_null();
        view_->poles.clear();
        std::vector<Lines3D> lines;
        if (net) {
            const Json &poles = patch_of(surface(), patch_).at("poles");
            const size_t columns = poles.at(0).size();
            Lines3D made;
            made.color = QColor("#fde499");
            made.in_front = true;
            for (const Json &row : poles)
                for (const Json &p : row) view_->poles.emplace_back(p.at(0).get<float>(), p.at(1).get<float>(), p.at(2).get<float>());
            for (size_t i = 0; i < view_->poles.size(); ++i) {
                if (i % columns) made.points.insert(made.points.end(), {view_->poles[i], view_->poles[i - 1]});
                if (i >= columns) made.points.insert(made.points.end(), {view_->poles[i], view_->poles[i - columns]});
            }
            lines.push_back(std::move(made));
        }
        const View3D::Camera camera = view_->camera();
        if (current_.is_null()) view_->clear();
        else view_->show({mesh_of(current_, QColor("#5fa9b3"))}, std::move(lines));
        view_->set_camera(camera);
        view_->chosen = selected_;
        view_->set_caption(current_.is_null() ? "No geometry to display" : "");
    }
    void controls() {
        const bool ready = !current_.is_null(), locked = !valid_ || lesson_on_;
        sheet_->setVisible(!lesson_on_);
        sheet_->setEnabled(valid_);
        net_->setVisible(kind() == "surface");
        kind_->setEnabled(!lesson_on_);
        guide_->setEnabled(!locked);
        import_->setEnabled(!locked);
        apply_->setEnabled(valid_ && at_[0]->isEnabled());
        add_->setVisible(kind() == "reference");
        add_->setEnabled(ready && bool_of(current_, "solidOnly"));
        export_->setEnabled(ready);
        relief_->setEnabled(ready && !lesson_on_);
        lesson_->setVisible(lesson_on_);
        keep_->setVisible(exported_);
    }
    void fields() {
        const Json &sheet = surface(), &net = patch_of(sheet, patch_), &poles = net.at("poles");
        const size_t count = patches_of(sheet), rows = poles.size(), columns = poles.at(0).size();
        const bool locked = !valid_ || lesson_on_;
        const std::string axis = string_of(sheet, "axis");
        patches_->clear();
        for (size_t i = 0; i < count; ++i) patches_->addItem("Patch " + QString::number(i + 1));
        patches_->setCurrentIndex(static_cast<int>(patch_));
        if (!axis.empty()) axis_->setCurrentIndex(axis == "v");
        axis_->setEnabled(count == 1 && !locked);
        join_->setEnabled(!locked && count < 16);
        drop_->setEnabled(!locked && count > 1);
        continuity_->setCurrentIndex(string_of(net, "continuity") == "tangent");
        continuity_->setVisible(patch_ > 0);
        seam_->setVisible(patch_ > 0);
        const Json *trim = member(sheet, "trim");
        for (size_t i = 0; i < 4; ++i) trim_[i]->setValue(trim ? trim->at(i).get<double>() : static_cast<double>(i % 2));
        const bool spline = string_of(net, "kind") == "bspline";
        basis_->setCurrentIndex(spline);
        degree_u_->setEnabled(spline);
        degree_v_->setEnabled(spline);
        const Json *degrees = member(net, "degrees");
        degree_u_->setValue(degrees ? degrees->at(0).get<double>() : static_cast<double>(std::min<size_t>(3, rows - 1)));
        degree_v_->setValue(degrees ? degrees->at(1).get<double>() : static_cast<double>(std::min<size_t>(3, columns - 1)));
        row_->setEnabled(!locked && rows < 8 && !(count > 1 && axis == "v"));
        column_->setEnabled(!locked && columns < 8 && !(count > 1 && axis == "u"));
        point_->clear();
        for (size_t i = 0; i < rows * columns; ++i) point_->addItem(QString::fromUtf8("Row %1 \xc2\xb7 column %2").arg(1 + i / columns).arg(1 + i % columns));
        selected_ = std::min(selected_, static_cast<int>(rows * columns) - 1);
        point_->setCurrentIndex(selected_);
        const size_t row = static_cast<size_t>(selected_) / columns, column = static_cast<size_t>(selected_) % columns;
        const bool led = follows(sheet, patch_, row, column);
        driven_->setVisible(led);
        for (size_t i = 0; i < 3; ++i) {
            at_[i]->setEnabled(!led);
            at_[i]->setValue(poles.at(row).at(column).at(i).get<double>());
        }
        const Json *weights = member(net, "weights");
        weight_->setEnabled(!led);
        weight_->setValue(weights ? weights->at(row).at(column).get<double>() : 1);
        apply_->setEnabled(valid_ && !led);
        view_->chosen = selected_;
        view_->update();
    }

    // ---- changes
    void apply_point() {
        attempt([&] {
            const size_t columns = patch_of(surface(), patch_).at("poles").at(0).size();
            const size_t row = static_cast<size_t>(selected_) / columns, column = static_cast<size_t>(selected_) % columns;
            const double height = at_[2]->value();
            commit(with_pole(surface(), {patch_, row, column, {at_[0]->value(), at_[1]->value(), height}, text(basis_->currentData().toString()),
                                         {static_cast<int>(degree_u_->value()), static_cast<int>(degree_v_->value())}, weight_->value()}),
                   patch_, selected_, [this, height] {
                       if (!lesson_on_ || selected_ != 5 || height < 12) return;
                       raised_ = true;
                       instruction_->setText("Turn the patch to inspect its crown. Export STEP to finish the exchange exercise.");
                   });
        });
    }
    // The kernel has the last word: what it refuses is not kept.
    void commit(const Json &sheet, size_t next_patch, int next_point, const std::function<void()> &applied = nullptr, const Done &refused = nullptr) {
        const unsigned long long ticket = ++revision_;
        current_ = Json();
        controls();
        Json data = Json::object();
        data["surface"] = sheet;
        ask(
            editor_, this, "/api/solid-cad/surface", data,
            [=](const Json &answer) {
                if (ticket != revision_) return;
                Json kept = sheet;
                if (string_of(kept, "kind") == "sheet") kept["patches"] = answer.at("resolvedPatches");
                if (lesson_on_) practice_ = kept;
                else held_["surface"] = kept;
                patch_ = next_patch;
                selected_ = next_point;
                built(answer);
                if (!lesson_on_) store();
                if (applied) applied();
            },
            [=](const QString &trouble) {
                if (ticket != revision_) return;
                build();
                refusal_ = trouble;  // said again once what was there before is shown
                say(trouble);
                if (refused) refused(trouble);
            });
    }

    // ---- the outline
    void open_outline() {
        const Json *boundary = member(surface(), "boundary");
        rings_ = boundary ? *boundary : Json::array({Json::array()});
        ring_ = 0;
        auto *page = new QDialog(this);
        outline_ = page;
        page->setObjectName("outline-dialog");
        page->setAttribute(Qt::WA_DeleteOnClose);
        page->setWindowTitle("Surface trim outline");
        auto *column = new QVBoxLayout(page);
        loop_ = named(choice_field("outline-loop", {}), "Loop");
        column->addWidget(loop_);
        pad_ = new LoopPad;
        pad_->patches = patches_of(surface());
        pad_->along_u = string_of(surface(), "axis", "u") == "u";
        column->addWidget(pad_, 1);
        column->addWidget(hint("U increases rightward and V upward. The lower-left corner is 0, 0. Click vertices in order around the outline or hole."));
        column->addWidget(new QLabel("UV coordinates, one U, V pair per line"));
        coordinates_ = named(new QPlainTextEdit, "UV coordinates, one U, V pair per line");
        coordinates_->setObjectName("outline-points");
        coordinates_->setMaximumHeight(110);
        column->addWidget(coordinates_);
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        row->addWidget(square_ = push("outline-square", "Use unit square", page, [this] {
            rings_.at(0) = Json::parse("[[0,0],[1,0],[1,1],[0,1]]");
            show_loop();
        }));
        row->addWidget(push("outline-back", "Remove last point", page, [this] {
            Json left = Json::array();
            for (size_t i = 0; i + 1 < rings_.at(ring_).size(); ++i) left.push_back(rings_.at(ring_).at(i));
            rings_.at(ring_) = left;
            show_loop();
        }));
        row->addWidget(hole_ = push("outline-hole", "Add hole", page, [this] {
            if (!read_ring()) return;
            rings_.push_back(Json::array());
            ring_ = rings_.size() - 1;
            show_loop();
        }));
        row->addWidget(fill_ = push("outline-drop", "Remove hole", page, [this] {
            Json left = Json::array();
            for (size_t i = 0; i < rings_.size(); ++i)
                if (i != ring_) left.push_back(rings_.at(i));
            rings_ = left;
            ring_ = 0;
            show_loop();
        }));
        outline_status_ = new QLabel;
        outline_status_->setObjectName("outline-status");
        outline_status_->setWordWrap(true);
        column->addWidget(outline_status_);
        auto *end = new QHBoxLayout;
        column->addLayout(end);
        const auto keep = [this](bool clear) {
            if (!clear && !read_ring()) return;
            commit(with_boundary(surface(), clear ? Json() : rings_), patch_, selected_,
                   [this] {
                       if (outline_) outline_->close();
                   },
                   [this](const QString &trouble) {
                       if (outline_) outline_status_->setText(trouble);
                   });
        };
        end->addWidget(push("outline-apply", "Apply outline", page, [keep] { keep(false); }));
        end->addWidget(push("outline-clear", "Clear outline and holes", page, [keep] { keep(true); }));
        end->addWidget(push("outline-cancel", "Cancel", page, [page] { page->close(); }));
        connect(loop_, &QComboBox::activated, page, [this](int i) {
            if (!read_ring()) return loop_->setCurrentIndex(static_cast<int>(ring_));
            ring_ = static_cast<size_t>(i);
            show_loop();
        });
        connect(coordinates_, &QPlainTextEdit::textChanged, page, [this] {
            if (!writing_) read_ring();
        });
        pad_->add = [this](P2 at) {
            if (!read_ring() || rings_.at(ring_).size() >= 64) return;
            rings_.at(ring_).push_back(point(at));
            show_loop();
        };
        show_loop();
        open_at(page, 480, 720);
        page->open();
    }
    void show_loop() {
        writing_ = true;
        loop_->clear();
        for (size_t i = 0; i < rings_.size(); ++i) loop_->addItem(i ? "Hole " + QString::number(i) : QString("Outer boundary"));
        loop_->setCurrentIndex(static_cast<int>(ring_));
        coordinates_->setPlainText(text(loop_text(rings_.at(ring_))));
        fill_->setEnabled(ring_ > 0);
        hole_->setEnabled(rings_.size() < 9);
        square_->setEnabled(ring_ == 0);
        writing_ = false;
        read_ring();
    }
    bool read_ring() {
        try {
            rings_.at(ring_) = read_loop(text(coordinates_->toPlainText()));
            outline_status_->setText(QString());
        } catch (const std::exception &e) {
            outline_status_->setText(e.what());
            return false;
        }
        pad_->rings = rings_;
        pad_->active = ring_;
        pad_->update();
        return true;
    }

    // ---- exchange
    void write(const QString &file) {
        const unsigned long long ticket = revision_;
        attempt([&] {
            export_step(editor_, payload(), file, [=, alive = QPointer<ExchangeDialog>(this)](const QString &trouble) {
                if (!alive || ticket != revision_) return;
                if (!trouble.isEmpty()) return say(trouble);
                say("STEP file exported.");
                if (!raised_) return;
                instruction_->setText("Practice complete. Keep this surface in the project or exit to restore your own.");
                exported_ = true;
                controls();
            });
        });
    }
    void add_to_part() {
        if (!bool_of(current_, "solidOnly") || !member(held_, "reference")) return;
        const Json reference = held_.at("reference");
        add_step(editor_, string_of(reference, "content"), [this, reference, alive = QPointer<ExchangeDialog>(this)](const QString &trouble) {
            if (!alive) return;
            if (!trouble.isEmpty()) return say(trouble);
            if (held_.at("reference") != reference) return;
            held_["reference"] = Json();
            store();
            leave();
        });
    }
    void prepare_relief() {
        if (current_.is_null() || lesson_on_) return;
        attempt([&] {
            const Json &b = current_.at("bounds");
            const auto size = [&](size_t i) { return b.at(i + 3).get<double>() - b.at(i).get<double>(); };
            if (size(0) <= 1e-6 || size(1) <= 1e-6 || size(2) <= 1e-6) throw std::runtime_error("Choose geometry with relief across X, Y and Z.");
            const auto placed = [this](const char *name) {
                const auto *field = editor_.window()->findChild<QDoubleSpinBox *>(name);
                return field ? field->value() : 0;
            };
            const double x = placed("solid-x"), y = placed("solid-y");
            check_placement(current_, x, y, bed_of(editor_), 1e-6, "Adjust the part placement to fit the work area.");
            const unsigned long long ticket = revision_;
            ReliefSource source{"geometry.stl", {}, x, y, size(0), size(1), size(2), Json()};
            ask(
                editor_, this, "/api/solid-cad/exchange-stl", payload(),
                [=](const Json &answer) mutable {
                    if (ticket != revision_ || current_.is_null()) return;
                    source.stl = answer.at("file").get<std::string>();
                    leave();
                    modeller_.give_relief(source);
                    if (modeller_.take_relief) editor_.say("Geometry loaded for top-access relief. Review depth, cutter and stepover.");
                },
                [this](const QString &trouble) { say(trouble); });
        });
    }

    // ---- practice
    void begin_lesson() {
        lesson_on_ = true;
        raised_ = exported_ = false;
        practice_ = saddle(true);
        before_ = patch_;
        patch_ = 0;
        selected_ = 5;
        instruction_->setText("Raise row 2, column 2 to Z = 12 mm and apply the point. The control net pulls the smooth patch toward it.");
        build();
    }
    void end_lesson(bool keep) {
        lesson_on_ = raised_ = exported_ = false;
        if (keep) {
            held_["surface"] = practice_;
            store();
        } else {
            patch_ = before_;
        }
        build();
    }

    Editor &editor_;
    Modeller &modeller_;
    NetView *view_;
    Json held_, current_, practice_, rings_;
    size_t patch_ = 0, before_ = 0, ring_ = 0;
    int asking_ = 0;
    bool leaving_ = false;
    int selected_ = 0;
    unsigned long long revision_ = 0;
    bool valid_ = true, lesson_on_ = false, raised_ = false, exported_ = false, writing_ = false;
    QString refusal_;
    QPointer<QDialog> outline_;
    QLabel *status_, *instruction_ = nullptr, *driven_ = nullptr, *seam_ = nullptr, *outline_status_ = nullptr;
    QWidget *lesson_, *net_;
    QGroupBox *sheet_;
    LoopPad *pad_ = nullptr;
    QPlainTextEdit *coordinates_ = nullptr;
    QComboBox *kind_, *patches_ = nullptr, *axis_ = nullptr, *continuity_ = nullptr, *basis_ = nullptr, *point_ = nullptr, *loop_ = nullptr;
    QDoubleSpinBox *trim_[4] = {}, *at_[3] = {}, *degree_u_ = nullptr, *degree_v_ = nullptr, *weight_ = nullptr;
    QPushButton *import_, *export_, *add_, *relief_, *keep_ = nullptr, *join_ = nullptr, *drop_ = nullptr, *apply_ = nullptr, *row_ = nullptr,
                                                     *column_ = nullptr, *guide_ = nullptr, *square_ = nullptr, *hole_ = nullptr, *fill_ = nullptr;
};

}  // namespace

void open_exchange(Editor &editor, const QString &step_file) {
    auto *page = new ExchangeDialog(editor);
    page->open();
    if (!step_file.isEmpty()) page->import(step_file);
}

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite
