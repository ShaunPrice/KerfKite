#include <QBoxLayout>
#include <QFileDialog>

#include "../core/setup.hpp"
#include "panel.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

namespace {

class Tiles : public QWidget {
public:
    explicit Tiles(Editor &editor) : editor_(editor) {
        setObjectName("tilingPanel");
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 0, 0, 0);
        column->addWidget(hint(
            "For a design larger than the machine can reach. Set the work area to the size of the whole sheet, design and preview the job, then divide it into "
            "tiles the size of the machine's "
            "travel. Cut a tile, slide the sheet along by exactly one tile against a fence or pins, set work zero at the next tile's front-left corner, and "
            "cut the next. Cuts that cross from one "
            "tile to the next meet at the tile's edge. Router, knife and laser jobs can be tiled; a laser's beam is put out wherever a cut leaves a tile."));
        auto *fields = new Fields;
        column->addLayout(fields);
        fields->add("Tile width", width_ = number_field("tileWidth", 10, 10000, 300, 1, 10, "mm"));
        fields->add("Tile height", height_ = number_field("tileHeight", 10, 10000, 200, 1, 10, "mm"));
        column->addWidget(divide_ = push("tilePlan", "Divide the previewed job into tiles", &editor, [this] { divide(); }));
        column->addWidget(state_ = hint(QString()));
        state_->setObjectName("tileState");
        column->addWidget(list_ = new QWidget);
        list_->setObjectName("tileList");
        rows_ = new QVBoxLayout(list_);
        rows_->setContentsMargins(0, 0, 0, 0);
        connect(&editor, &Editor::document_replaced, this, [this] {
            plan_ = Json();
            show();
        });
        show();
    }

    bool export_to(size_t tile, const QString &file) {
        try {
            fresh();
            std::string program;
            for (const Json &line : plan_.at("tiles").at(tile).at("lines")) program += line.get<std::string>() + "\n";
            write_file(file, program);
            editor_.say("Exported " + file.section('/', -1) + "." + cutter_warning(plan_), bool_of(plan_, "cuts_too_deep"));
            return true;
        } catch (const std::exception &e) {
            editor_.say(e.what(), true);
            return false;
        }
    }

private:
    void divide() {
        if (!editor_.preview_current()) return editor_.say("Generate a current preview first", true);
        if (editor_.preview().contains("rotary")) return editor_.say("Tiling does not apply to rotary jobs", true);
        Json data = Json::object();
        try {
            data["project"] = editor_.request();
        } catch (const std::exception &e) {
            return editor_.say(e.what(), true);
        }
        data["tile_width"] = width_->value();
        data["tile_height"] = height_->value();
        plan_ = Json();
        show();
        divide_->setEnabled(false);
        ask_design(editor_, "/api/tile", data, [this, project = data.at("project")](const Json &answer) {
            divide_->setEnabled(true);
            if (answer.contains("error")) return editor_.say(text(string_of(answer, "error")), true);
            plan_ = answer;
            project_ = project;
            show();
            editor_.say(QString::number(plan_.at("tiles").size()) + " tiles ready. Cut them in order and move the sheet by one tile between them.");
        });
    }
    void fresh() {
        if (plan_.is_null() || editor_.request() != project_) refuse("The design or its settings changed. Divide the job into tiles again.");
    }
    void show() {
        state_->setText(text(tiles_state(plan_)));
        while (QLayoutItem *item = rows_->takeAt(0)) {
            item->widget()->deleteLater();
            delete item;
        }
        if (plan_.is_null()) return;
        for (size_t i = 0; i < plan_.at("tiles").size(); ++i) {
            const Json &tile = plan_.at("tiles").at(i);
            auto *row = new QWidget;
            auto *line = new QGridLayout(row);
            line->setContentsMargins(0, 4, 0, 4);
            auto *label = new QLabel(text(tile_label(tile)));
            label->setWordWrap(true);
            line->addWidget(label, 0, 0, 1, 2);
            const std::string name = std::to_string(static_cast<int>(number(tile, "column"))) + "_" + std::to_string(static_cast<int>(number(tile, "row")));
            line->addWidget(push(("tile_export_" + name).c_str(), "Export…", this,
                                 [this, i] {
                                     const QString chosen =
                                         QFileDialog::getSaveFileName(this, "Export tile", text(tile_file(plan_.at("tiles").at(i))), "G-code (*.nc)");
                                     if (!chosen.isEmpty()) export_to(i, chosen);
                                 }),
                            1, 0);
            line->addWidget(push(("tile_run_" + name).c_str(), "Run this tile", this, [this, i] { run(i); }), 1, 1);
            rows_->addWidget(row);
        }
    }
    void run(size_t index) {
        try {
            fresh();
        } catch (const std::exception &e) {
            return editor_.say(e.what(), true);
        }
        // The tick beside Run: the operator's word for one job.
        auto *confirmed = editor_.window()->findChild<QCheckBox *>("confirmed");
        if (!confirmed || !confirmed->isChecked()) return editor_.say("Tick the check that work zero, tool, head and clearances are right for this tile", true);
        Json word;
        if (!cutter_agreed(editor_, plan_, word)) return;
        if (!confirmed->isChecked()) return editor_.say("The machine changed while you were asked. Check it and tick the box again.", true);
        try {
            fresh();
        } catch (const std::exception &e) {
            return editor_.say(e.what(), true);
        }
        const Json &tile = plan_.at("tiles").at(index);
        Json data = Json::object();
        if (!word.is_null()) data["cutter_confirmed"] = word;
        data["project"] = project_;
        data["confirmed"] = true;
        data["tile"] = Json{{"width", plan_.at("tile_width")}, {"height", plan_.at("tile_height")}, {"column", tile.at("column")}, {"row", tile.at("row")}};
        // A tile cannot follow a probed surface. It is asked for as it is ticked, so that the workstation says so instead of cutting it level.
        if (const auto *follow = editor_.window()->findChild<QCheckBox *>("levelUse"); follow && follow->isChecked()) data["leveled"] = true;
        confirmed->setChecked(false);
        const QString name =
            QString("Tile column %1, row %2 submitted: ").arg(static_cast<int>(number(tile, "column")) + 1).arg(static_cast<int>(number(tile, "row")) + 1);
        editor_.command("/api/run", std::move(data), [this, name](const Json &answer) {
            editor_.say(name + QString::number(static_cast<long long>(number(answer, "lines"))) +
                        " lines. Work zero must be at this tile's front-left corner.");
        });
    }

    Editor &editor_;
    QDoubleSpinBox *width_, *height_;
    QPushButton *divide_;
    QLabel *state_;
    QWidget *list_;
    QVBoxLayout *rows_;
    Json plan_, project_;
};

}  // namespace

QWidget *tiles_panel(Editor &editor) { return new Tiles(editor); }
bool export_tile(QWidget *panel, size_t tile, const QString &file) { return static_cast<Tiles *>(panel)->export_to(tile, file); }

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite
