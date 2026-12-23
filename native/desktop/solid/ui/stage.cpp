#include "stage.hpp"

#include <QBoxLayout>
#include <QKeyEvent>

#include "../../form.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

Stage::Stage(Modeller &modeller) : modeller_(modeller), view_(new View3D) {
    setObjectName("solid-stage");
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(6, 6, 6, 2);
    auto *top = new QHBoxLayout;
    column->addLayout(top);
    auto *title = new QLabel("Solid modeller");
    title->setStyleSheet("font-size:16px;font-weight:bold");
    top->addWidget(title, 1);
    top->addWidget(guide_ = push("solid-guide", "Guided plate tutorial", this, [this] { modeller_.begin_lesson(); }));

    lesson_ = new QWidget;
    lesson_->setObjectName("solid-lesson");
    auto *lesson = new QVBoxLayout(lesson_);
    lesson->setContentsMargins(8, 6, 8, 6);
    lesson->addWidget(lesson_title_ = new QLabel);
    lesson_title_->setObjectName("solid-lesson-title");
    lesson_title_->setStyleSheet("font-weight:bold");
    lesson->addWidget(lesson_text_ = new QLabel);
    lesson_text_->setObjectName("solid-instruction");
    lesson_text_->setWordWrap(true);
    auto *choices = new QHBoxLayout;
    lesson->addLayout(choices);
    choices->addWidget(keep_ = push("solid-keep", "Keep lesson model", this, [this] { modeller_.end_lesson(true); }));
    choices->addWidget(push("solid-exit", "Exit tutorial", this, [this] { modeller_.end_lesson(false); }));
    choices->addStretch(1);
    column->addWidget(lesson_);

    view_->setObjectName("solid-canvas");
    view_->setAccessibleName("3D CAD view. Drag or use the arrow keys to turn. Shift-drag, right-drag or Shift and the arrow keys to move. F fits the model.");
    view_->installEventFilter(this);
    modeller_.view = view_;
    column->addWidget(view_, 1);
    column->addWidget(hint(QString::fromUtf8("Millimetres \xc2\xb7 Drag to turn \xc2\xb7 Shift-drag to move \xc2\xb7 Scroll to zoom")));

    auto *tools = new QHBoxLayout;
    column->addLayout(tools);
    tools->addWidget(push("solid-fit", "Fit isometric", this, [this] { view_->look(View3D::View::Iso); }));
    tools->addWidget(push("solid-top", "Top view", this, [this] { view_->look(View3D::View::Top); }));
    auto *looks = choice_field("cad-view-solid", {{"", "View orientation"},
                                                  {"iso", "Isometric (Num 0)"},
                                                  {"front", "Front (Num 1)"},
                                                  {"back", "Back (Num 9)"},
                                                  {"right", "Right (Num 3)"},
                                                  {"left", "Left (Num 4)"},
                                                  {"top", "Top (Num 7)"},
                                                  {"bottom", "Bottom (Num 2)"},
                                                  {"fit", "Fit to view (F)"}});
    looks->setAccessibleName("View orientation");
    connect(looks, &QComboBox::activated, this, [this, looks](int chosen) {
        if (chosen > 0) camera(modeller_.editor(), looks->itemData(chosen).toString().toStdString());
        looks->setCurrentIndex(0);
        view_->setFocus();
    });
    tools->addWidget(looks, 1);
    auto *work = new QHBoxLayout;
    column->addLayout(work);
    work->addWidget(rebuild_ = push("solid-build", "Rebuild", this, [this] { modeller_.rebuild(); }));
    work->addWidget(export_ = push("solid-export", QString::fromUtf8("Export STL\xe2\x80\xa6"), this, [this] {
                        save_file(modeller_.editor(), "solid-part.stl", "STL (*.stl)", [this](const QString &file) {
                            export_stl(modeller_.editor(), file, [this, file](const QString &trouble) {
                                modeller_.say(trouble.isEmpty() ? "Exported " + file + "." : trouble, !trouble.isEmpty());
                            });
                        });
                    }));
    auto *measures = new QHBoxLayout;
    column->addLayout(measures);
    measures->addWidget(new QLabel("Overall size (mm)"));
    measures->addWidget(size_ = new QLabel);
    size_->setObjectName("solid-size");
    measures->addSpacing(12);
    measures->addWidget(new QLabel(QString::fromUtf8("Volume (mm\xc2\xb3)")));
    measures->addWidget(volume_ = new QLabel);
    measures->addStretch(1);
    volume_->setObjectName("solid-volume");
    for (QLabel *measure : {size_, volume_}) {
        measure->setStyleSheet("font-weight:bold");
        measure->setTextInteractionFlags(Qt::TextSelectableByMouse);
    }
    column->addWidget(status_ = new QLabel);
    status_->setObjectName("solid-status");
    status_->setWordWrap(true);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    connect(&modeller_, &Modeller::mesh_changed, this, [this] { show_mesh(); });
    connect(&modeller_, &Modeller::lesson_changed, this, [this] { show_lesson(); });
    connect(&modeller_, &Modeller::status_changed, this, [this] {
        status_->setText(modeller_.said());
        status_->setStyleSheet(modeller_.said_error() ? "color:#b3261e;font-weight:bold" : "");
    });
    show_mesh();
    show_lesson();
}

void Stage::show_mesh() {
    const Json &mesh = modeller_.mesh();
    const bool built = !mesh.is_null(), any = !modeller_.model().at("features").empty();
    rebuild_->setEnabled(any && !modeller_.failed());
    export_->setEnabled(built);
    const QString none = QString::fromUtf8("\xe2\x80\x94");
    size_->setText(built ? size_text(mesh, 2, true) : none);
    volume_->setText(built ? amount_text(mesh.at("volume").get<double>()) : none);
    const View3D::Camera camera = view_->camera();  // it stays through a rebuild
    view_->set_caption(built ? QString() : any ? "Awaiting solid geometry" : "Add a feature to start modelling");
    if (built) view_->show({mesh_of(mesh, QColor("#6fb3bd"))}, {});
    else view_->clear();
    view_->set_camera(camera);
}

void Stage::show_lesson() {
    const int step = modeller_.lesson_step();
    guide_->setEnabled(step < 0 && !modeller_.failed());
    lesson_->setVisible(step >= 0);
    if (step < 0) return;
    static const char *words[] = {
        "Set the width parameter to 80 and wait for the solid to rebuild. Check the overall X dimension.",
        "Select bore in the feature list and choose Suppress. Watch the through hole disappear.",
        "Choose Enable on the bore to restore the cut. Compare the volume.",
        "The rebuilt plate measures 80 mm across and has a through hole. Keep it to prepare a machining operation, or exit to return to your part."};
    lesson_title_->setText(step == 3 ? QString("Plate tutorial complete") : QString::fromUtf8("Plate tutorial \xc2\xb7 %1 of 3").arg(step + 1));
    lesson_text_->setText(words[step]);
    keep_->setVisible(step == 3);
}

bool Stage::eventFilter(QObject *watched, QEvent *event) {
    if (watched != view_ || event->type() != QEvent::KeyPress) return QWidget::eventFilter(watched, event);
    const auto *key = static_cast<QKeyEvent *>(event);
    if (key->modifiers() & (Qt::AltModifier | Qt::ControlModifier | Qt::MetaModifier)) return false;
    if (key->modifiers() & Qt::KeypadModifier) {
        static const std::pair<int, const char *> pad[] = {{Qt::Key_0, "iso"},  {Qt::Key_1, "front"}, {Qt::Key_9, "back"},  {Qt::Key_3, "right"},
                                                           {Qt::Key_4, "left"}, {Qt::Key_7, "top"},   {Qt::Key_2, "bottom"}};
        for (const auto &each : pad)
            if (key->key() == each.first) return camera(modeller_.editor(), each.second), true;
    }
    if (key->key() == Qt::Key_F) return view_->fit(), true;
    if (!(key->modifiers() & Qt::ShiftModifier)) return false;
    switch (key->key()) {
        case Qt::Key_Left: return view_->pan(-32, 0), true;
        case Qt::Key_Right: return view_->pan(32, 0), true;
        case Qt::Key_Up: return view_->pan(0, -32), true;
        case Qt::Key_Down: return view_->pan(0, 32), true;
        default: return false;
    }
}

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite
