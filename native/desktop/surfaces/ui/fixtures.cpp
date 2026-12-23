#include <QBoxLayout>
#include <QDoubleValidator>
#include <QGroupBox>
#include <QLineEdit>
#include <cmath>

#include "../core/setup.hpp"
#include "panel.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

namespace {

constexpr size_t kClamps = 64;

// A measure in millimetres, or nothing while it has not been taken.
QLineEdit *measure(const std::string &name) {
    auto *field = new QLineEdit;
    field->setObjectName(text(name));
    auto *numbers = new QDoubleValidator(-1000000, 1000000, 4, field);
    numbers->setLocale(QLocale::c());
    numbers->setNotation(QDoubleValidator::StandardNotation);
    field->setValidator(numbers);
    field->setPlaceholderText("mm");
    return field;
}
Json value_of(const QLineEdit *field) {
    bool read = false;
    const double value = QLocale::c().toDouble(field->text(), &read);
    return read ? Json(value) : Json();
}
void set(QLineEdit *field, const Json *value) { field->setText(value && value->is_number() ? text(plain(value->get<double>())) : QString()); }

const char *const kAxes[] = {"X", "Y", "Z"};
const std::pair<const char *, const char *> kTool[] = {
    {"diameter", "Tool envelope diameter"}, {"stickout", "Tip to holder base"}, {"holder_diameter", "Holder diameter"}, {"holder_length", "Holder length"}};

class Fixtures : public QWidget {
public:
    explicit Fixtures(Editor &editor) : editor_(editor) {
        setObjectName("fixtureCollisionPanel");
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 0, 0, 0);
        column->addWidget(hint("Check the posted XYZ moves against clamp boxes in work coordinates. Measure from the tool tip, with stock top at Z zero."));
        const auto group = [column](const QString &title) {
            auto *box = new QGroupBox(title);
            auto *fields = new Fields;
            box->setLayout(fields);
            column->addWidget(box);
            return fields;
        };
        Fields *head = group("Mounted head · mm");
        for (size_t i = 0; i < 4; ++i) head->add(kTool[i].second, tool_[i] = measure(std::string("fixture_") + kTool[i].first));
        Fields *tip = group("Starting tool tip · work coordinates, mm");
        for (size_t i = 0; i < 3; ++i) tip->add(kAxes[i], start_[i] = measure(std::string("fixture_start_") + kAxes[i]));
        for (QLineEdit *field : tool_) connect(field, &QLineEdit::editingFinished, this, [this] { keep(); });
        for (QLineEdit *field : start_) connect(field, &QLineEdit::editingFinished, this, [this] { keep(); });
        column->addLayout(clamp_boxes_ = new QVBoxLayout);
        column->addWidget(push("fixtureAdd", "Add clamp", &editor, [this] {
            Json next = setup();
            Json &clamps = next["fixtures"];
            if (clamps.size() >= kClamps) return results_->setText("Maximum 64 clamp boxes.");
            const Json blank = Json::array({Json(), Json(), Json()});
            clamps.push_back(Json{{"name", "Clamp " + std::to_string(clamps.size() + 1)}, {"min", blank}, {"max", blank}});
            save(std::move(next));
        }));
        column->addWidget(push("fixtureCheck", "Check generated preview", &editor, [this] { check(); }));
        column->addWidget(results_ = hint(QString()));
        results_->setObjectName("fixtureResults");
        auto *lesson = new QGroupBox("Clamp clearance lesson");
        auto *steps = new QVBoxLayout(lesson);
        column->addWidget(lesson);
        steps->addWidget(
            hint("Two contours require a rapid from X 10 to X 50 at Y 20. A 2 mm-wide clamp at X 30 reaches the side of the holder. Start at Y 21, then move "
                 "the clamp to Y 40 and "
                 "compare the results."));
        auto *fields = new Fields;
        steps->addLayout(fields);
        fields->add("Lesson clamp minimum Y", lesson_y_ = number_field("fixtureLessonY", -1000, 1000, 21, 2, 1, "mm"), true);
        steps->addWidget(push("fixtureLesson", "Run lesson simulation", &editor, [this] { learn(); }));
        steps->addWidget(lesson_results_ = hint(QString()));
        lesson_results_->setObjectName("fixtureLessonResults");
        connect(lesson_y_, &QDoubleSpinBox::valueChanged, this, [this] {
            ++lesson_;
            lesson_results_->clear();
        });
        connect(&editor, &Editor::changed, this, [this] { load(); });
        connect(&editor, &Editor::preview_changed, this, [this] { stale(); });
        load();
    }

private:
    struct Clamp {
        QGroupBox *box;
        QLineEdit *name;
        std::array<QLineEdit *, 3> low, high;
    };

    void stale() {
        ++asked_;
        results_->clear();
    }
    // What the fields hold, as the project keeps it.
    Json setup() const {
        Json tool = Json::object(), start = Json::array(), clamps = Json::array();
        for (size_t i = 0; i < 4; ++i) tool[kTool[i].first] = value_of(tool_[i]);
        for (const QLineEdit *field : start_) start.push_back(value_of(field));
        for (const Clamp &clamp : clamps_) {
            Json low = Json::array(), high = Json::array();
            for (const QLineEdit *field : clamp.low) low.push_back(value_of(field));
            for (const QLineEdit *field : clamp.high) high.push_back(value_of(field));
            clamps.push_back(Json{{"name", text(clamp.name->text())}, {"min", low}, {"max", high}});
        }
        return Json{{"tool", tool}, {"start", start}, {"fixtures", clamps}};
    }
    void keep() {
        if (!loading_) save(setup());
    }
    void save(Json next) {
        if (next == editor_.document().extra("fixtureSetup") || (editor_.document().extra("fixtureSetup").is_null() && next == setup() && blank(next))) return;
        stale();
        editor_.act([&] { editor_.document().keep_extra("fixtureSetup", std::move(next)); });  // no job depends on it
    }
    static bool blank(const Json &setup) {
        for (const Json &value : setup.at("tool"))
            if (!value.is_null()) return false;
        for (const Json &value : setup.at("start"))
            if (!value.is_null()) return false;
        return setup.at("fixtures").empty();
    }
    void load() {
        const Json saved = editor_.document().extra("fixtureSetup");
        if (loaded_ && saved == shown_) return;
        loaded_ = true;
        shown_ = saved;
        stale();
        const Quiet quiet(loading_);
        const Json none = Json::object();
        const Json *tool = member(saved, "tool"), *start = member(saved, "start"), *clamps = member(saved, "fixtures");
        for (size_t i = 0; i < 4; ++i) set(tool_[i], member(tool ? *tool : none, kTool[i].first));
        const auto entry = [](const Json *list, size_t i) { return list && list->is_array() && i < list->size() ? &list->at(i) : nullptr; };
        for (size_t i = 0; i < 3; ++i) set(start_[i], entry(start, i));
        const size_t count = clamps && clamps->is_array() ? std::min(kClamps, clamps->size()) : 0;
        while (clamps_.size() > count) {
            clamps_.back().box->hide();
            clamps_.back().box->deleteLater();
            clamps_.pop_back();
        }
        while (clamps_.size() < count) add_clamp();
        for (size_t k = 0; k < count; ++k) {
            const Json &clamp = clamps->at(k);
            clamps_[k].name->setText(text(words(clamp, "name", "Clamp " + std::to_string(k + 1))));
            for (size_t i = 0; i < 3; ++i) {
                set(clamps_[k].low[i], entry(member(clamp, "min"), i));
                set(clamps_[k].high[i], entry(member(clamp, "max"), i));
            }
        }
    }
    void add_clamp() {
        const size_t place = clamps_.size();
        const std::string id = "clamp" + std::to_string(place);
        Clamp clamp;
        clamp.box = new QGroupBox("Clamp box · mm");
        auto *fields = new Fields;
        clamp.box->setLayout(fields);
        clamp.name = new QLineEdit;
        clamp.name->setObjectName(text(id + "_name"));
        clamp.name->setMaxLength(80);
        fields->add("Fixture name", clamp.name, true);
        for (size_t i = 0; i < 3; ++i) {
            fields->add(QString(kAxes[i]) + " minimum", clamp.low[i] = measure(id + "_min_" + kAxes[i]));
            fields->add(QString(kAxes[i]) + " maximum", clamp.high[i] = measure(id + "_max_" + kAxes[i]));
        }
        for (QLineEdit *field : clamp.box->findChildren<QLineEdit *>()) connect(field, &QLineEdit::editingFinished, this, [this] { keep(); });
        fields->addWidget(push((id + "_remove").c_str(), "Remove clamp", this,
                               [this, place] {
                                   Json next = setup(), clamps = Json::array();
                                   for (size_t k = 0; k < next.at("fixtures").size(); ++k)
                                       if (k != place) clamps.push_back(next.at("fixtures").at(k));
                                   next["fixtures"] = std::move(clamps);
                                   save(std::move(next));
                               }),
                          fields->rowCount(), 0, 1, 2);
        clamp_boxes_->addWidget(clamp.box);
        clamps_.push_back(clamp);
    }
    static void show(QLabel *out, const Json &report) {
        QString words = text(clearance(report));
        for (const std::string &contact : contacts(report)) words += "\n" + text(contact);
        out->setText(words);
    }
    void check() {
        keep();
        stale();
        if (!editor_.preview_current()) return results_->setText("Generate a current toolpath preview first.");
        Json data = setup();
        data["lines"] = editor_.preview().at("lines");
        ask_design(editor_, "/api/fixture-collision", data, [this, asked = asked_](const Json &report) {
            if (asked != asked_) return;
            if (report.contains("error")) results_->setText(text(string_of(report, "error")));
            else show(results_, report);
        });
    }
    void learn() {
        const unsigned lesson = ++lesson_;
        const auto refused = [this, lesson](const Json &answer) {
            if (lesson != lesson_) return true;
            if (answer.contains("error")) lesson_results_->setText(text(string_of(answer, "error")));
            return answer.contains("error");
        };
        ask_design(editor_, "/api/generate", lesson_job(), [this, refused, y = lesson_y_->value()](const Json &job) {
            if (refused(job)) return;
            ask_design(editor_, "/api/fixture-collision", lesson_check(job.at("lines"), y), [this, refused](const Json &report) {
                if (!refused(report)) show(lesson_results_, report);
            });
        });
    }

    Editor &editor_;
    std::array<QLineEdit *, 4> tool_;
    std::array<QLineEdit *, 3> start_;
    std::vector<Clamp> clamps_;
    QVBoxLayout *clamp_boxes_;
    QDoubleSpinBox *lesson_y_;
    QLabel *results_, *lesson_results_;
    Json shown_;
    unsigned asked_ = 0, lesson_ = 0;
    bool loading_ = false, loaded_ = false;
};

}  // namespace

QWidget *fixtures_panel(Editor &editor) { return new Fixtures(editor); }

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite
