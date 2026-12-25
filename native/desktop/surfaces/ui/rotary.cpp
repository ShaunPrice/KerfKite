#include "../core/rotary.hpp"

#include <QBoxLayout>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QPlainTextEdit>
#include <QSlider>
#include <QTimer>
#include <cmath>
#include <map>

#include "../../view3d.hpp"
#include "panel.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

namespace {

constexpr size_t kDrawn = 20000;  // cuts of a preview shown at once

class Rotary : public QWidget {
public:
    explicit Rotary(Editor &editor) : editor_(editor) {
        setObjectName("rotaryPanel");
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 0, 0, 0);
        auto *fields = new Fields;
        column->addLayout(fields);
        fields->add("Cylinder diameter", diameter_ = number_field("rotaryDiameter", 1, 2000, 50, 3, 1, "mm"));
        fields->add("Start angle", angle_ = number_field("rotaryAngle", -360000, 360000, 0, 3, 5, "°"));
        fields->add("Design axis to wrap",
                    axis_ = choice_field("rotaryAxis", {{"Y", "Y → angle (X stays axial)"}, {"X", "X → angle (Y design becomes axial)"}}), true);
        fields->add("Direction", direction_ = choice_field("rotaryDirection", {{"1", "Positive"}, {"-1", "Reverse"}}));
        fields->add("Feed reference", feed_ = choice_field("rotaryFeed", {{"surface", "Nominal stock surface"}, {"cut", "At cutting radius"}}));
        fields->add("Postprocessor",
                    post_ = choice_field("rotaryPost", {{"linuxcnc", "LinuxCNC · router or pen export"},
                                                        {"grblhal", "grblHAL · rotary router, laser or pen"},
                                                        {"xpro-v5", "xPRO V5 · independent A (XYAZ firmware)"}}),
                    true);
        fields->add("Physical rotary axis",
                    output_ = choice_field("rotaryOutput", {{"A", "A around X · radial Z"}, {"B", "B around Y · radial Z"}, {"C", "C around Z · radial X"}}),
                    true);
        column->addWidget(fixture_ = new QCheckBox("Check fixture clearance envelope"));
        fixture_->setObjectName("rotaryFixture");
        limits_ = new QWidget;
        auto *limits = new Fields;
        limits->setContentsMargins(0, 0, 0, 0);
        limits_->setLayout(limits);
        column->addWidget(limits_);
        limits->add("Axial minimum", min_ = number_field("rotaryMin", -2000, 2000, 0, 3, 1, "mm"));
        limits->add("Axial maximum", max_ = number_field("rotaryMax", -2000, 2000, 300, 3, 1, "mm"));
        limits->add("Minimum tool-tip radius", radius_ = number_field("rotaryRadius", 0, 1000, 0, 3, 1, "mm"), true);
        column->addWidget(size_ = hint(QString()));
        size_->setObjectName("rotarySize");
        column->addWidget(push("rotaryWorkspace", "Set design span to one revolution", &editor, [this] {
            const Json setup = this->setup();
            if (editor_.act([&] {
                    editor_.document().edit(
                        [&](Document::Parts &parts) { parts.settings[words(setup, "wrap_axis") == "X" ? "width" : "height"] = circumference(setup); });
                }))
                report("The design span is one full revolution.");
        }));
        auto *border = new Fields;
        column->addLayout(border);
        border->add("Periodic border cycles", cycles_ = number_field("rotaryCycles", 1, 60, 6, 0), true);
        column->addWidget(push("rotaryBorder", "Add seamless periodic border", &editor, [this] {
            attempt([this] {
                const Change change = add_border(drawing_of(editor_), setup(), cycles_->value());
                if (apply(editor_, change)) report(text(change.message));
            });
        }));
        column->addWidget(
            push("rotarySeam", "Check seam endpoints", &editor, [this] { attempt([this] { report(text(check_seam(editor_.request(), setup()))); }); }));
        column->addWidget(push("rotaryPreview", "Preview wrapped job", &editor, [this] { preview(); }));
        column->addWidget(report_ = hint(QString()));
        report_->setObjectName("rotaryStatus");

        result_ = new QWidget;
        auto *shown = new QVBoxLayout(result_);
        shown->setContentsMargins(0, 0, 0, 0);
        column->addWidget(result_);
        shown->addWidget(view_ = new View3D);
        view_->setObjectName("rotaryCanvas");
        view_->setAccessibleName("Wrapped toolpath simulation. Drag to turn, right-drag to move, scroll to zoom.");
        view_->setMinimumHeight(240);
        auto *looking = new Fields;
        shown->addLayout(looking);
        const auto slider = [](const char *name, int low, int high, int value) {
            auto *made = new QSlider(Qt::Horizontal);
            made->setObjectName(name);
            made->setRange(low, high);
            made->setValue(value);
            return made;
        };
        looking->add("Inspect around cylinder", orbit_ = slider("rotaryOrbit", -180, 180, 0), true);
        looking->add("Simulated cuts", progress_ = slider("rotaryProgress", 0, 1000, 1000), true);
        shown->addWidget(play_ = push("rotaryPlay", "Play simulation", &editor, [this] { play(); }));
        shown->addWidget(metrics_ = hint(QString()));
        metrics_->setObjectName("rotaryMetrics");
        shown->addWidget(new QLabel("Posted rotary instructions"));
        shown->addWidget(code_ = new QPlainTextEdit);
        code_->setObjectName("rotaryCode");
        code_->setAccessibleName("Posted rotary instructions");
        code_->setReadOnly(true);
        code_->setMinimumHeight(140);
        connect(orbit_, &QSlider::valueChanged, this, [this] { draw(); });
        connect(progress_, &QSlider::valueChanged, this, [this] {
            if (!playing_) stop();
            draw();
        });
        connect(&clock_, &QTimer::timeout, this, [this] {
            playing_ = true;
            progress_->setValue(std::min(1000, started_ + static_cast<int>(since_.elapsed() / 6)));
            playing_ = false;
            if (progress_->value() >= 1000) stop();
        });

        column->addWidget(export_ = push("rotaryExport", "Export rotary G-code…", &editor, [this] {
                              const QString chosen = QFileDialog::getSaveFileName(this, "Export rotary G-code", file_name(), "G-code (*.ngc *.nc)");
                              if (!chosen.isEmpty()) export_to(chosen);
                          }));
        column->addWidget(confirmed_ =
                              new QCheckBox("I verified the independent rotary drive,\ndegrees calibration, tool, work zero\nand fixture for this program"));
        confirmed_->setObjectName("rotaryConfirmed");
        connect(confirmed_, &QCheckBox::toggled, this, [this] { allow(); });
        column->addWidget(run_ = push("rotaryRun", "Stream reviewed rotary job", &editor, [this] { run(); }));
        column->addWidget(target_ = hint(QString()));
        target_->setObjectName("rotaryAvailability");

        for (QDoubleSpinBox *field : {diameter_, angle_, min_, max_, radius_}) connect(field, &QDoubleSpinBox::valueChanged, this, [this] { edited(); });
        for (QComboBox *field : {axis_, direction_, feed_, post_, output_}) connect(field, &QComboBox::currentIndexChanged, this, [this] { edited(); });
        connect(fixture_, &QCheckBox::toggled, this, [this] { edited(); });
        connect(&editor, &Editor::changed, this, [this] { load(); });
        connect(&editor, &Editor::document_replaced, this, [this] { report(QString()); });
        connect(&editor, &Editor::preview_changed, this, [this] { review(); });
        connect(&editor, &Editor::status_changed, this, [this] { allow(); });
        editor.add_run_options([this](const Json &preview) {
            if (!preview.is_object() || !preview.contains("rotary")) return Json::object();
            return rotary_run(reviewed_, editor_.status(), protocol(), confirmed_->isChecked());
        });
        load();
        review();
    }

private:
    Json setup() const { return rotary_setup(editor_.document().extra("rotary")); }
    std::string protocol() const {
        const Json value = editor_.document().setting("protocol");
        return value.is_string() ? value.get<std::string>() : std::string();
    }
    void report(const QString &text, bool error = false) {
        report_->setText(text);
        mark_error(report_, error);
        report_->setVisible(!text.isEmpty());
    }
    void attempt(const std::function<void()> &work) {
        try {
            work();
        } catch (const std::exception &e) {
            report(e.what(), true);
        }
    }
    void load() {
        const Quiet quiet(loading_);
        const Json o = setup();
        diameter_->setValue(number(o, "diameter"));
        angle_->setValue(number(o, "angle_offset"));
        const auto choose = [](QComboBox *box, const QString &value) { box->setCurrentIndex(std::max(0, box->findData(value))); };
        choose(axis_, text(words(o, "wrap_axis")));
        choose(direction_, number(o, "direction") < 0 ? "-1" : "1");
        choose(feed_, text(words(o, "feed_reference")));
        choose(post_, text(words(o, "postprocessor")));
        choose(output_, text(words(o, "output_axis")));
        const Json *fixture = member(o, "fixture");
        fixture_->setChecked(fixture != nullptr);
        limits_->setVisible(fixture != nullptr);
        if (fixture) {
            min_->setValue(number(*fixture, "axial_min"));
            max_->setValue(number(*fixture, "axial_max"));
            radius_->setValue(number(*fixture, "min_radius"));
        }
        size_->setText("One revolution spans " + text(fixed(circumference(o), 4)) + " mm of design.");
        allow();
    }
    void edited() {
        if (loading_) return;
        report(QString());
        // A field shows fewer places than the project may hold: what was not touched stays as it was.
        const Json held = setup();
        const auto value = [](const QDoubleSpinBox *field, const Json &from, const char *name) {
            const double was = number(from, name, NAN);
            return std::fabs(was - field->value()) < .00051 ? was : field->value();
        };
        const Json limits = member(held, "fixture") ? held.at("fixture") : Json::object();
        Json next = Json::object();
        next["diameter"] = value(diameter_, held, "diameter");
        next["wrap_axis"] = text(axis_->currentData().toString());
        next["angle_offset"] = value(angle_, held, "angle_offset");
        next["direction"] = direction_->currentData() == "-1" ? -1 : 1;
        next["postprocessor"] = text(post_->currentData().toString());
        next["output_axis"] = text(output_->currentData().toString());
        next["feed_reference"] = text(feed_->currentData().toString());
        if (fixture_->isChecked())
            next["fixture"] = Json{{"axial_min", value(min_, limits, "axial_min")},
                                   {"axial_max", value(max_, limits, "axial_max")},
                                   {"min_radius", value(radius_, limits, "min_radius")}};
        std::string refused;
        editor_.act([&] {
            try {
                check_rotary(next);
                editor_.document().set_extra("rotary", next);
            } catch (const std::exception &e) {
                refused = e.what();
                throw;
            }
        });
        if (!refused.empty()) report(text(refused), true);
    }
    void preview() {
        Json request = Json::object();
        const Json options = setup();
        try {
            request["project"] = editor_.request();
        } catch (const std::exception &e) {
            return report(e.what(), true);
        }
        request["options"] = options;
        const unsigned long long revision = editor_.document().revision();
        report("Building wrapped toolpath…");
        ask_design(editor_, "/api/rotary", request, [this, revision, options, project = request.at("project")](const Json &job) {
            if (job.contains("error")) return report(text(string_of(job, "error")), true);
            if (revision != editor_.document().revision()) return report("The setup changed while posting. Preview again.", true);
            if (!job.contains("rotary") || !job.contains("segments") || job.at("segments").empty())
                return report("The server did not return a wrapped toolpath.", true);
            next_ = options;
            editor_.show_preview(job, project, true);
            QString warnings;
            if (const Json *list = member(job, "warnings"))
                for (const Json &warning : *list) warnings += (warnings.isEmpty() ? "" : " ") + text(warning.get<std::string>());
            report(warnings);
            editor_.say("Wrapped program selected." + cutter_warning(job), bool_of(job, "cuts_too_deep"));
        });
    }
    // Another preview is shown, or none: what was reviewed here is no longer the job.
    void review() {
        stop();
        const Json &job = editor_.preview();
        reviewed_ = job.is_object() && job.contains("rotary") ? next_ : Json();
        next_ = Json();
        confirmed_->setChecked(false);
        result_->setVisible(!reviewed_.is_null());
        if (!reviewed_.is_null()) {
            metrics_->setText(text(describe_rotary(job, reviewed_)));
            const Json &lines = job.at("lines");
            QString code;
            for (size_t i = 0; i < std::min<size_t>(120, lines.size()); ++i) code += text(lines.at(i).get<std::string>()) + "\n";
            code_->setPlainText(code + (lines.size() > 120 ? "…" : ""));
            progress_->setValue(1000);
            draw();
            view_->look(View3D::View::Iso);
        }
        allow();
    }
    void allow() {
        const Json &status = editor_.status();
        const QString reason = text(rotary_blocked(reviewed_, status, protocol()));
        const bool ready = reason.isEmpty() && !bool_of(status, "commanding");
        if (!reason.isEmpty()) confirmed_->setChecked(false);
        confirmed_->setEnabled(ready);
        run_->setEnabled(ready && confirmed_->isChecked());
        export_->setEnabled(!reviewed_.is_null());
        target_->setText(!reason.isEmpty()              ? reason
                         : bool_of(status, "simulated") ? "Target: rotary simulator."
                                                        : "Target: connected physical grblHAL controller.");
    }
    void run() {
        attempt([this] {
            Json word;
            if (editor_.preview_current() && !cutter_agreed(editor_, editor_.preview(), word)) return;
            Json data = rotary_run(reviewed_, editor_.status(), protocol(), confirmed_->isChecked());
            const std::string blocked = rotary_blocked(reviewed_, editor_.status(), protocol());
            if (!blocked.empty()) refuse(blocked);
            if (!editor_.preview_current()) refuse("Rotary setup or design changed. Generate a new wrapped preview.");
            data["project"] = editor_.previewed_request();
            data["confirmed"] = true;  // by the tick above, for this program
            if (!word.is_null()) data["cutter_confirmed"] = word;
            confirmed_->setChecked(false);
            editor_.command("/api/run", std::move(data), [this](const Json &) {
                report("Submitted the reviewed rotary program. Monitor the controller status.");
                editor_.say("Submitted the reviewed rotary program.");
            });
        });
    }
    QString file_name() const {
        const std::string post = words(reviewed_, "postprocessor");
        return text("rotary-" + post + (post == "linuxcnc" ? ".ngc" : ".nc"));
    }

public:
    bool export_to(const QString &file) {
        try {
            if (reviewed_.is_null() || !editor_.preview_current()) refuse("Rotary setup or design changed. Generate a new wrapped preview.");
            std::string program;
            for (const Json &line : editor_.preview().at("lines")) program += line.get<std::string>() + "\n";
            write_file(file, program);
            report("Exported the reviewed wrapped program." + cutter_warning(editor_.preview()), bool_of(editor_.preview(), "cuts_too_deep"));
            return true;
        } catch (const std::exception &e) {
            report(e.what(), true);
            return false;
        }
    }

private:
    void play() {
        if (clock_.isActive()) return stop();
        if (progress_->value() >= 1000) progress_->setValue(0);
        started_ = progress_->value();
        since_.start();
        clock_.start(16);
        play_->setText("Pause simulation");
    }
    void stop() {
        clock_.stop();
        play_->setText("Play simulation");
    }
    // The job on its cylinder. The stock is drawn down to the deepest cut, so that every cut on the near side shows.
    void draw() {
        const Json &job = editor_.preview();
        if (reviewed_.is_null() || !job.is_object() || !job.contains("segments")) return view_->clear();
        const Json &cuts = job.at("segments"), &box = job.at("bounds");
        const size_t around = words(reviewed_, "wrap_axis") == "X" ? 0 : 1, along = 1 - around;
        const double radius = number(reviewed_, "diameter") / 2, turn = kPi / 180, start = (number(reviewed_, "angle_offset") + orbit_->value()) * turn;
        const double per_mm = number(reviewed_, "direction") / radius, low = box.at(along).get<double>(), high = box.at(along + 2).get<double>(),
                     middle = (low + high) / 2;
        const auto at = [middle](double axial, double angle, double r) {
            return QVector3D(static_cast<float>(axial - middle), static_cast<float>(-r * std::cos(angle)), static_cast<float>(r * std::sin(angle)));
        };
        double deepest = 0, strongest = 1;
        for (const Json &s : cuts) {
            deepest = std::min(deepest, s.at(4).get<double>());
            if (s.size() > 5 && s.at(5).is_number()) strongest = std::max(strongest, s.at(5).get<double>());
        }
        const double core = std::max(radius * .02, radius + deepest - radius * .01), margin = std::max(1.0, radius * .15);
        Mesh3D stock;
        stock.color = QColor("#b9925e");
        constexpr int sides = 72;
        for (const double end : {low - margin, high + margin}) {
            for (int i = 0; i < sides; ++i) stock.points.push_back(at(end, i * 2 * kPi / sides, core));
            stock.points.push_back(at(end, 0, 0));
        }
        for (int i = 0; i < sides; ++i) {
            const int next = (i + 1) % sides, far = sides + 1;
            stock.triangles.insert(stock.triangles.end(),
                                   {{i, far + i, far + next}, {i, far + next, next}, {sides, i, next}, {far + sides, far + next, far + i}});
        }
        std::vector<Lines3D> lines(2);
        lines[0].color = QColor("#8fa9b3");  // the stock's surface, at its ends
        for (const double end : {low - margin, high + margin})
            for (int i = 0; i < sides; ++i)
                for (const int k : {i, i + 1}) lines[0].points.push_back(at(end, k * 2 * kPi / sides, radius));
        lines[1].color = QColor("#ffffff");  // the seam
        for (int i = 0; i < 24; ++i)
            for (const double share : {i / 24.0, (i + .5) / 24})
                lines[1].points.push_back(at(low - margin + (high - low + 2 * margin) * share, start, radius * 1.002));
        const bool laser = words(job, "mode") == "laser";
        std::map<int, Lines3D> cut;
        const size_t shown = static_cast<size_t>(std::ceil(static_cast<double>(cuts.size()) * progress_->value() / 1000)),
                     stride = std::max<size_t>(1, (cuts.size() + kDrawn - 1) / kDrawn);
        for (size_t j = 0; j < shown; j += stride) {
            const Json &s = cuts.at(j);
            const double a = s.at(around).get<double>() * per_mm + start, b = s.at(around + 2).get<double>() * per_mm + start;
            const double z1 = s.at(4).get<double>(), z0 = s.size() > 6 && s.at(6).is_number() ? s.at(6).get<double>() : z1;
            const double from = s.at(along).get<double>(), to = s.at(along + 2).get<double>();
            const double strength = laser && s.size() > 5 && s.at(5).is_number() ? s.at(5).get<double>() / strongest : 1;
            const int level = std::max(0, std::min(10, static_cast<int>(std::lround(strength * 10))));
            Lines3D &batch = cut[level];
            const int parts = std::max(1, std::min(200, static_cast<int>(std::ceil(std::fabs(b - a) / (kPi / 22)))));
            for (int k = 0; k < parts; ++k)
                for (const double t : {double(k) / parts, double(k + 1) / parts})
                    batch.points.push_back(at(from + (to - from) * t, a + (b - a) * t, radius + z0 + (z1 - z0) * t));
        }
        for (auto &[level, batch] : cut) {
            const double share = .18 + .082 * level;  // from the stock's colour to the cut's
            const QColor from = stock.color, to = laser ? QColor("#5a1c04") : QColor("#0d4f5a");
            batch.color = QColor::fromRgbF(static_cast<float>(from.redF() + (to.redF() - from.redF()) * share),
                                           static_cast<float>(from.greenF() + (to.greenF() - from.greenF()) * share),
                                           static_cast<float>(from.blueF() + (to.blueF() - from.blueF()) * share));
            lines.push_back(std::move(batch));
        }
        view_->show(std::vector<Mesh3D>{std::move(stock)}, std::move(lines));
    }

    Editor &editor_;
    QDoubleSpinBox *diameter_, *angle_, *min_, *max_, *radius_, *cycles_;
    QComboBox *axis_, *direction_, *feed_, *post_, *output_;
    QCheckBox *fixture_, *confirmed_;
    QWidget *limits_, *result_;
    QLabel *size_, *report_, *metrics_, *target_;
    View3D *view_;
    QSlider *orbit_, *progress_;
    QPlainTextEdit *code_;
    QPushButton *play_, *export_, *run_;
    QTimer clock_;
    QElapsedTimer since_;
    int started_ = 0;
    bool loading_ = false, playing_ = false;
    Json reviewed_, next_;  // the setup of the current wrapped preview, and of the one about to be shown
};

}  // namespace

QWidget *rotary_panel(Editor &editor) { return new Rotary(editor); }
bool export_rotary(QWidget *panel, const QString &file) { return static_cast<Rotary *>(panel)->export_to(file); }

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite
