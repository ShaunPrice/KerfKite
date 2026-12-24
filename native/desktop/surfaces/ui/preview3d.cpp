#include <QAction>
#include <QBoxLayout>
#include <QDockWidget>
#include <QMainWindow>
#include <cmath>
#include <map>

#include "../../view3d.hpp"
#include "../core/setup.hpp"
#include "panel.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

namespace {

class Preview3D : public QDockWidget {
public:
    explicit Preview3D(Editor &editor) : QDockWidget("3D preview", editor.window()), editor_(editor) {
        setObjectName("preview3d_dock");
        auto *content = new QWidget;
        auto *column = new QVBoxLayout(content);
        column->setContentsMargins(4, 2, 4, 4);
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        auto *label = new QLabel("Stock thickness");
        row->addWidget(label);
        row->addWidget(thickness_ = number_field("simulate_thickness", .01, 200, 10, 2, 1, "mm"));
        label->setBuddy(thickness_);
        thickness_->setAccessibleName("Stock thickness");
        row->addWidget(simulate_ = push("simulateStock", "Simulate sampled stock removal", &editor, [this] { simulate(); }));
        row->addWidget(paths_ = new QCheckBox("Show paths"));
        paths_->setObjectName("preview3d_paths");
        paths_->setChecked(true);
        connect(paths_, &QCheckBox::toggled, this, [this] { draw(); });
        row->addStretch(1);
        const std::pair<const char *, View3D::View> views[] = {
            {"Iso", View3D::View::Iso}, {"Top", View3D::View::Top}, {"Front", View3D::View::Front}, {"Right", View3D::View::Right}};
        for (const auto &[name, view] : views)
            row->addWidget(push((std::string("preview3d_") + name).c_str(), name, &editor, [this, view = view] { view_->look(view); }));
        column->addWidget(view_ = new View3D, 1);
        view_->setObjectName("preview3d");
        view_->setAccessibleName("3D toolpath preview. Drag to turn, right-drag to move, scroll to zoom.");
        view_->setToolTip(
            "Drag to turn, right-drag to move, scroll to zoom. Shows paths and optional sampled stock removal. Fine features may be missed; this is not a "
            "holder or clamp collision check.");
        setWidget(content);
        connect(thickness_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
            if (!loading_) editor_.act([&] { editor_.document().set("stock_thickness", value); });
        });
        connect(&editor, &Editor::changed, this, [this] {
            const Quiet quiet(loading_);
            thickness_->setValue(editor_.document().number("stock_thickness"));
        });
        connect(&editor, &Editor::preview_changed, this, [this] {
            ++asked_;
            stock_ = Json();
            draw();
        });
    }

protected:
    void showEvent(QShowEvent *event) override {
        QDockWidget::showEvent(event);
        draw();
    }

private:
    void simulate() {
        Json request;
        try {
            // An ordinary cut is shown with the relief panel's cutter shape, as in the web editor.
            const auto *shape = editor_.window()->findChild<QComboBox *>("reliefTool");
            request = stock_request(editor_.preview(), editor_.document().settings(), shape ? text(shape->currentData().toString()) : "flat");
        } catch (const std::exception &e) {
            return editor_.say(e.what(), true);
        }
        simulate_->setEnabled(false);
        ask_design(editor_, "/api/simulate", request, [this, asked = asked_](const Json &answer) {
            simulate_->setEnabled(true);
            if (asked != asked_) return;
            if (answer.contains("error")) return editor_.say(text(string_of(answer, "error")), true);
            stock_ = answer;
            draw();
            QString words;
            for (const Json &warning : answer.at("warnings")) words += (words.isEmpty() ? "" : " ") + text(warning.get<std::string>());
            editor_.say(words);
        });
    }
    // The stock's sampled top, darker where it is cut deeper, on its sides.
    std::vector<Mesh3D> stock() const {
        std::map<int, Mesh3D> bands;
        const Json &heights = stock_.at("heights");
        const int n = static_cast<int>(heights.size());
        const double x = number(stock_, "x"), y = number(stock_, "y"), dx = number(stock_, "width") / (n - 1), dy = number(stock_, "height") / (n - 1),
                     floor = -number(stock_, "stock_thickness");
        const auto z = [&heights](int i, int j) { return heights.at(static_cast<size_t>(j)).at(static_cast<size_t>(i)).get<double>(); };
        const auto at = [&](int i, int j, double height) {
            return QVector3D(static_cast<float>(x + i * dx), static_cast<float>(y + j * dy), static_cast<float>(height));
        };
        const auto quad = [](Mesh3D &mesh, const std::array<QVector3D, 4> &corners) {
            const int first = static_cast<int>(mesh.points.size());
            mesh.points.insert(mesh.points.end(), corners.begin(), corners.end());
            mesh.triangles.push_back({first, first + 1, first + 2});
            mesh.triangles.push_back({first, first + 2, first + 3});
        };
        for (int j = 0; j + 1 < n; ++j)
            for (int i = 0; i + 1 < n; ++i) {
                const double depth = std::fabs(z(i, j) + z(i + 1, j) + z(i + 1, j + 1) + z(i, j + 1)) / 4;
                quad(bands[static_cast<int>(std::lround(std::min(35.0, depth * 5) / 5))],
                     {at(i, j, z(i, j)), at(i + 1, j, z(i + 1, j)), at(i + 1, j + 1, z(i + 1, j + 1)), at(i, j + 1, z(i, j + 1))});
            }
        std::vector<Mesh3D> out;
        for (auto &[band, mesh] : bands) {
            mesh.color = QColor::fromHslF(static_cast<float>((38 - std::min(30, band * 5)) / 360.0), .42f, static_cast<float>((66 - band * 5) / 100.0));
            out.push_back(std::move(mesh));
        }
        Mesh3D sides;
        sides.color = QColor("#a5834f");
        for (int k = 0; k + 1 < n; ++k) {
            quad(sides, {at(k, 0, floor), at(k + 1, 0, floor), at(k + 1, 0, z(k + 1, 0)), at(k, 0, z(k, 0))});
            quad(sides, {at(k + 1, n - 1, floor), at(k, n - 1, floor), at(k, n - 1, z(k, n - 1)), at(k + 1, n - 1, z(k + 1, n - 1))});
            quad(sides, {at(0, k + 1, floor), at(0, k, floor), at(0, k, z(0, k)), at(0, k + 1, z(0, k + 1))});
            quad(sides, {at(n - 1, k, floor), at(n - 1, k + 1, floor), at(n - 1, k + 1, z(n - 1, k + 1)), at(n - 1, k, z(n - 1, k))});
        }
        quad(sides, {at(0, n - 1, floor), at(n - 1, n - 1, floor), at(n - 1, 0, floor), at(0, 0, floor)});
        out.push_back(std::move(sides));
        return out;
    }
    void draw() {
        if (!isVisible()) return;
        const Json &job = editor_.preview();
        if (!job.is_object() || !job.contains("segments")) {
            view_->set_caption("Preview the toolpath to see it here.");
            return view_->clear();
        }
        view_->set_caption(job.contains("rotary") ? "Shown flat. The Rotary tab shows this job on its cylinder." : "");
        const Json &box = job.at("bounds");
        const float left = static_cast<float>(box.at(0).get<double>() - 5), bottom = static_cast<float>(box.at(1).get<double>() - 5),
                    right = static_cast<float>(box.at(2).get<double>() + 5), top = static_cast<float>(box.at(3).get<double>() + 5);
        std::vector<Lines3D> lines(1);
        lines[0].color = QColor("#7f9aa8");  // the stock top round the work
        const QVector3D corners[] = {{left, bottom, 0}, {right, bottom, 0}, {right, top, 0}, {left, top, 0}};
        for (size_t i = 0; i < 4; ++i) lines[0].points.insert(lines[0].points.end(), {corners[i], corners[(i + 1) % 4]});
        const bool laser = words(job, "mode") == "laser";
        std::map<int, Lines3D> depths;
        const size_t cuts = paths_->isChecked() ? job.at("segments").size() : 0;
        for (size_t k = 0; k < cuts; ++k) {
            const Json &s = job.at("segments").at(k);
            if (laser && s.size() > 5 && s.at(5).is_number() && s.at(5).get<double>() == 0) continue;
            const auto at = [&s](size_t i) { return static_cast<float>(s.at(i).get<double>()); };
            const float end = at(4), begin = s.size() > 6 && s.at(6).is_number() ? at(6) : end;
            std::vector<QVector3D> &points = depths[static_cast<int>(std::lround(std::min(100.0, std::fabs(static_cast<double>(end)) * 20) / 10))].points;
            points.emplace_back(at(0), at(1), begin);
            points.emplace_back(at(2), at(3), end);
        }
        for (auto &[depth, batch] : depths) {
            batch.color = QColor::fromHslF(static_cast<float>((190 + depth * 10) / 360.0), .8f, .65f);
            lines.push_back(std::move(batch));
        }
        view_->show(stock_.is_null() ? std::vector<Mesh3D>() : stock(), std::move(lines));
    }

    Editor &editor_;
    QDoubleSpinBox *thickness_;
    QPushButton *simulate_;
    QCheckBox *paths_;
    View3D *view_;
    Json stock_;
    unsigned asked_ = 0;
    bool loading_ = false;
};

}  // namespace

void add_preview_3d(Editor &editor) {
    auto *window = qobject_cast<QMainWindow *>(editor.window());
    if (!window) return;
    auto *dock = new Preview3D(editor);
    window->addDockWidget(Qt::BottomDockWidgetArea, dock);
    dock->hide();
    window->resizeDocks({dock}, {340}, Qt::Vertical);
    QAction *action = editor.add_action("View", "preview_3d", "&3D preview", QKeySequence("Ctrl+3"), [dock] {
        dock->setVisible(!dock->isVisible());
        if (dock->isVisible()) dock->raise();
    });
    action->setCheckable(true);
    QObject::connect(dock, &QDockWidget::visibilityChanged, action, [dock, action] { action->setChecked(dock->isVisible()); });
}

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite
