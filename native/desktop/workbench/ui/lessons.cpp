// The machining lessons (machining-lessons.html): change one setting, and see how the machine would cut.
#include <QBoxLayout>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QTabWidget>
#include <cmath>

#include "../../form.hpp"
#include "../core/commands.hpp"
#include "../core/lessons.hpp"
#include "inside.hpp"

namespace kerfkite {
namespace desktop {

using namespace workbench;

namespace {

// A drawing of `box` millimetres (or units), as large as it fits.
class Sketch : public QWidget {
public:
    Sketch(const char *name, const QString &what, const QRectF &box, bool up) : box_(box), up_(up) {
        setObjectName(name);
        setAccessibleName(what);
        setMinimumSize(320, 240);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    std::function<void(QPainter &)> draw;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(rect(), QColor("#f1f6f6"));
        painter.setRenderHint(QPainter::Antialiasing);
        const double scale = std::min(width() / box_.width(), height() / box_.height());
        painter.translate(width() / 2.0, height() / 2.0);
        painter.scale(scale, up_ ? -scale : scale);
        painter.translate(-box_.center());
        if (draw) draw(painter);
    }

private:
    QRectF box_;
    bool up_;
};

QPen line(const char *color, double width, Qt::PenStyle style = Qt::SolidLine) {
    QPen pen{QColor(color), width, style};
    pen.setCapStyle(Qt::RoundCap);
    return pen;
}

QPolygonF polygon(const Json &path) {
    QPolygonF out;
    for (const Json &p : path) out << QPointF(p.at(0).get<double>(), p.at(1).get<double>());
    return out;
}

QLabel *answer(const char *name) {
    auto *made = new QLabel;
    made->setObjectName(name);
    made->setWordWrap(true);
    return made;
}

QLabel *words(const QString &text) {
    auto *made = new QLabel(text);
    made->setWordWrap(true);
    return made;
}

}  // namespace

class Lessons : public Beside {
public:
    explicit Lessons(Editor &editor) : Beside(editor, "machining_lessons", "Machining lessons", {900, 620}) {
        auto *column = new QVBoxLayout(this);
        column->addWidget(words("Change one setting, generate a toolpath and inspect how the machine would cut this sample plate. Nothing here changes your project or reaches a machine."));
        tabs_ = new QTabWidget;
        tabs_->setObjectName("lesson_tabs");
        tabs_->addTab(playback(), "Toolpath playback");
        tabs_->addTab(trim(), "Trim two lines");
        tabs_->addTab(loft(), "Section a loft");
        tabs_->addTab(workshops(), "Workshops in the editor");
        column->addWidget(tabs_, 1);
        change_lesson();
    }

    void begin(const QString &place) {
        if (place == "trim-practice") tabs_->setCurrentIndex(1);
        else if (place == "loft-practice") tabs_->setCurrentIndex(2);
        else if (!place.isEmpty()) tabs_->setCurrentIndex(0);
        bring();
    }

private:
    static QWidget *pair(QWidget *left, QWidget *right) {
        auto *page = new QWidget;
        auto *row = new QHBoxLayout(page);
        row->addWidget(left, 2);
        row->addWidget(right, 3);
        return page;
    }

    QWidget *playback() {
        auto *left = new QWidget, *right = new QWidget;
        auto *form = new QVBoxLayout(left);
        head_ = choice_field("lesson", {{kLessons[0].mode, kLessons[0].head}, {kLessons[1].mode, kLessons[1].head}, {kLessons[2].mode, kLessons[2].head}});
        head_->setAccessibleName("Machining head");
        form->addWidget(new QLabel("Machining head"));
        form->addWidget(head_);
        form->addWidget(title_ = answer("lesson_title"));
        form->addWidget(challenge_ = answer("challenge"));
        form->addWidget(setting_label_ = answer("setting-label"));
        form->addWidget(setting_ = number_field("setting", 0, 15, 1, 2, 1));
        setting_label_->setBuddy(setting_);
        form->addWidget(push("lesson_generate", "Generate lesson preview", this, [this] { generate(); }));
        form->addWidget(feedback_ = answer("feedback"));
        form->addStretch(1);
        auto *column = new QVBoxLayout(right);
        motion_ = new Sketch("motion", "Top view of generated cutting paths", {4, 0, 70, 50}, true);
        motion_->draw = [this](QPainter &painter) { draw_motion(painter); };
        column->addWidget(motion_, 3);
        step_ = new QSlider(Qt::Horizontal);
        step_->setObjectName("lesson_step");
        step_->setAccessibleName("Toolpath playback");
        step_->setRange(0, 100);
        step_->setValue(100);
        step_->setEnabled(false);
        column->addWidget(new QLabel("Toolpath playback"));
        column->addWidget(step_);
        column->addWidget(metrics_ = answer("lesson_metrics"));
        code_ = new QPlainTextEdit;
        code_->setObjectName("lesson_code");
        code_->setAccessibleName("Generated G-code");
        code_->setReadOnly(true);
        code_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        column->addWidget(new QLabel("Generated G-code"));
        column->addWidget(code_, 2);
        QObject::connect(head_, &QComboBox::currentIndexChanged, this, [this] { change_lesson(); });
        QObject::connect(setting_, &QDoubleSpinBox::valueChanged, this, [this] { reset(); });
        QObject::connect(step_, &QSlider::valueChanged, this, [this] {
            if (!result_.is_null()) metrics_->setText(text(lesson_metrics(result_, step_->value())));
            motion_->update();
        });
        return pair(left, right);
    }

    const Lesson &lesson() const { return kLessons[std::max(0, head_->currentIndex())]; }

    void reset() {
        ++ticket_;
        result_ = Json();
        step_->setEnabled(false);
        for (QLabel *label : {feedback_, metrics_}) label->clear();
        code_->clear();
        motion_->update();
    }

    void change_lesson() {
        const Lesson &now = lesson();
        title_->setText("<b>" + QString(now.title) + "</b>");
        challenge_->setText(now.task);
        setting_label_->setText(now.label);
        setting_->setSingleStep(now.step);
        setting_->setRange(now.low, now.high);
        setting_->setValue(now.initial);
        reset();
    }

    void generate() {
        reset();
        const unsigned ticket = ticket_;
        const double setting = setting_->value();
        const Lesson &now = lesson();
        QPointer<Lessons> alive(this);
        editor_.workstation().ask("POST", "/api/generate", lesson_project(now, setting), [alive, ticket, setting, &now](const Json &answer) {
            if (!alive || ticket != alive->ticket_) return;
            if (!answer.contains("lines")) return alive->feedback_->setText(text(string_of(answer, "error")));
            alive->result_ = answer;
            alive->step_->setEnabled(true);
            alive->step_->setValue(100);
            QString code;
            for (const Json &each : answer.at("lines")) code += text(each.get<std::string>()) + '\n';
            alive->code_->setPlainText(code);
            alive->metrics_->setText(text(lesson_metrics(answer, 100)));
            alive->motion_->update();
            alive->feedback_->setText(lesson_feedback(now, setting).c_str());
        });
    }

    void draw_motion(QPainter &painter) {
        painter.setPen(line("#8eaaad", 0.3, Qt::DashLine));
        painter.drawRect(QRectF(15, 12, 47, 26));
        if (result_.is_null()) return;
        const Json &segments = result_.at("segments");
        const auto count = static_cast<size_t>(std::floor(static_cast<double>(segments.size()) * step_->value() / 100 + 0.5));
        for (size_t i = 0; i < count; ++i) {
            const Json &s = segments.at(i);
            QPen pen = line("#0c6668", 0.45);
            if (std::string(lesson().mode) == "laser" && s.size() > 5 && s.at(5).is_number())  // darker where there is more power
                pen.setColor(QColor::fromHslF(24 / 360.0f, 0.85f, static_cast<float>(std::max(0.0, 0.75 - 0.4 * s.at(5).get<double>() / 750))));
            painter.setPen(pen);
            painter.drawLine(QPointF(s.at(0).get<double>(), s.at(1).get<double>()), QPointF(s.at(2).get<double>(), s.at(3).get<double>()));
        }
    }

    QWidget *trim() {
        auto *left = new QWidget;
        auto *form = new QVBoxLayout(left);
        form->addWidget(words("<b>Trim two lines at a crossing</b>"));
        form->addWidget(words("Make an inside corner by keeping the left arm of the horizontal line and the upper arm of the vertical line. Change either side to see which ends will be trimmed."));
        horizontal_ = choice_field("trim-horizontal", {{"", "Choose a side"}, {"left", "Left"}, {"right", "Right"}});
        vertical_ = choice_field("trim-vertical", {{"", "Choose a side"}, {"upper", "Upper"}, {"lower", "Lower"}});
        auto *fields = new QFormLayout;
        fields->addRow("Keep horizontal arm", horizontal_);
        fields->addRow("Keep vertical arm", vertical_);
        form->addLayout(fields);
        form->addWidget(trim_feedback_ = answer("trim-feedback"));
        form->addWidget(words("In the editor, open <b>Design, Trim &amp; join</b>, click each side to keep, inspect the preview and choose <b>Apply join</b>."));
        form->addStretch(1);
        auto *sketch = new Sketch("trim-result", "Crossing lines with the retained corner shown in green", {0, 0, 80, 50}, false);
        sketch->draw = [this](QPainter &painter) {
            painter.setPen(line("#879b9b", 0.5, Qt::DashLine));
            painter.drawLine(QPointF(5, 25), QPointF(75, 25));
            painter.drawLine(QPointF(40, 45), QPointF(40, 5));
            if (!trimmed_.contains("path")) return;
            painter.setPen(line("#12646a", 1.8));
            painter.drawPolyline(polygon(trimmed_.at("path")));
        };
        const auto practise = [this, sketch] {
            trimmed_ = trim_lesson(text(horizontal_->currentData().toString()), text(vertical_->currentData().toString()));
            trim_feedback_->setText(text(string_of(trimmed_, "feedback")));
            sketch->update();
        };
        QObject::connect(horizontal_, &QComboBox::currentIndexChanged, this, practise);
        QObject::connect(vertical_, &QComboBox::currentIndexChanged, this, practise);
        practise();
        return pair(left, sketch);
    }

    QWidget *loft() {
        auto *left = new QWidget;
        auto *form = new QVBoxLayout(left);
        form->addWidget(words("<b>Section a loft</b>"));
        form->addWidget(words("A duct rises 20 mm from a 40 × 24 mm rectangular base to a circular outlet. Change the outlet and slide the cutting plane through the duct. Can you make a "
                              "31 × 23 mm section halfway up, with its centre 2 mm to the right of the base?"));
        auto *fields = new QFormLayout;
        // Beyond the lesson's limits, so that it can say what they are.
        fields->addRow("Outlet diameter", diameter_ = number_field("loft-diameter", 0, 100, 18, 1, 0.5, "mm"));
        fields->addRow("Outlet centre offset X", offset_ = number_field("loft-offset", -100, 100, 4, 1, 0.5, "mm"));
        level_ = new QSlider(Qt::Horizontal);
        level_->setObjectName("loft-level");
        level_->setAccessibleName("Section height Z");
        level_->setRange(0, 40);  // half millimetres
        level_->setValue(20);
        level_label_ = answer("loft-level-value");
        fields->addRow(level_label_, level_);
        form->addLayout(fields);
        form->addWidget(size_ = answer("loft-size"));
        form->addWidget(loft_feedback_ = answer("loft-feedback"));
        form->addWidget(hint("How to predict the section: at 10 mm the plane is halfway up the duct. Average the base width and outlet diameter to get the section width. Average the base depth "
                             "and outlet diameter to get its depth. The section centre travels the same fraction of the outlet offset."));
        form->addWidget(hint("Try it in 3D CAD: add a Two-section loft. Set the base to Rectangle, 40 × 24 mm, and the top to Circle. Copy the outlet diameter and X offset above, leave the Y "
                             "offset at zero and set the loft height to 20 mm. With the origin at Z = 0 and no rotation, choose Horizontal section, enter the same Z inside the solid and choose "
                             "Prepare in CAM. Select the contour to check its width and height in Properties."));
        form->addStretch(1);
        auto *scroll = new QScrollArea;
        scroll->setWidget(left);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto *sketch = new Sketch("loft-drawing", "Top view of the rectangular base (grey), round outlet (dashed) and selected horizontal section", {-35, -23, 70, 46}, true);
        sketch->draw = [this](QPainter &painter) {
            painter.setPen(line("#77868a", 0.4));
            painter.drawRect(QRectF(-20, -12, 40, 24));
            if (!sectioned_.contains("outline")) return;
            const double r = number_of(sectioned_, "radius");
            painter.setPen(line("#9a531d", 0.55, Qt::DashLine));
            painter.drawEllipse(QPointF(number_of(sectioned_, "offset"), 0), r, r);
            painter.setPen(line("#075457", 0.6));
            painter.setBrush(QColor(19, 119, 122, 24));
            painter.drawPolygon(polygon(sectioned_.at("outline")));
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor("#075457"));
            painter.drawEllipse(QPointF(number_of(sectioned_, "centre"), 0), 0.55, 0.55);
        };
        const auto section = [this, sketch] {
            const double z = level_->value() / 2.0;
            sectioned_ = loft_lesson(diameter_->value(), offset_->value(), z);
            level_label_->setText("Section height Z · " + text(plain(z, 1)) + " mm");
            size_->setText("<b>" + text(string_of(sectioned_, "size")) + "</b>");
            loft_feedback_->setText(text(string_of(sectioned_, "feedback")));
            sketch->update();
        };
        QObject::connect(diameter_, &QDoubleSpinBox::valueChanged, this, section);
        QObject::connect(offset_, &QDoubleSpinBox::valueChanged, this, section);
        QObject::connect(level_, &QSlider::valueChanged, this, section);
        section();
        return pair(scroll, sketch);
    }

    QWidget *workshops() {
        auto *page = new QWidget;
        auto *column = new QVBoxLayout(page);
        column->addWidget(words("Practise in the editor with editable examples. In <b>3D CAD</b>, try the bearing mate or surface tutorial. In <b>CAM</b>, move the clamp and rerun fixture "
                                "clearance. In <b>Images</b>, use the sample raster or camera target. In <b>Projects</b>, choose <b>Try a sample</b> to convert a LightBurn badge."));
        for (const auto &[name, label, guide] : {std::array<const char *, 3>{"lesson_materials", "Read the materials guide", "MATERIALS"},
                                                 {"lesson_import", "Read the import tutorial", "LIGHTBURN-IMPORT"},
                                                 {"lesson_guide", "Open the user guide", "USER-GUIDE"}}) {
            auto *row = new QHBoxLayout;
            row->addWidget(push(name, label, this, [this, guide = QString(guide)] { open_guide(editor_, guide); }));
            row->addStretch(1);
            column->addLayout(row);
        }
        column->addStretch(1);
        return page;
    }

    QTabWidget *tabs_;
    QComboBox *head_, *horizontal_, *vertical_;
    QDoubleSpinBox *setting_, *diameter_, *offset_;
    QSlider *step_, *level_;
    QLabel *title_, *challenge_, *setting_label_, *feedback_, *metrics_, *trim_feedback_, *level_label_, *size_, *loft_feedback_;
    QPlainTextEdit *code_;
    Sketch *motion_;
    Json result_, trimmed_ = Json::object(), sectioned_ = Json::object();
    unsigned ticket_ = 0;
};

void open_lessons(Editor &editor, const QString &place) {
    Inside &in = inside(editor);
    if (!in.lessons) in.lessons = new Lessons(editor);
    in.lessons->begin(place);
}

void add_lessons(Editor &editor) {
    editor.add_action("Help", "lessons", "Machining &lessons", QKeySequence(), [&editor] { open_lessons(editor); });
}

}  // namespace desktop
}  // namespace kerfkite
