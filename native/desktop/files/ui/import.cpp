// Artwork and settings of other programs, reviewed before anything is added to the project.
#include <QBoxLayout>
#include <QFileDialog>
#include <QFileInfo>
#include <QPainter>
#include <QPainterPath>

#include "../../form.hpp"
#include "../../side_panel.hpp"
#include "../core/interchange.hpp"
#include "../core/lightburn.hpp"
#include "../core/script_text.hpp"
#include "common.hpp"
#include "kerfkite/errors.hpp"
#include "kerfkite/program_import.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

namespace {

const char *kPrograms[] = {"dxf", "nc", "ngc", "cnc", "tap", "gcode", "plt", "hpgl", "hpg", "ini"};

// The outlines of a draft, fitted.
class Outlines : public QWidget {
public:
    Outlines() {
        setObjectName("import-drawing");
        setAccessibleName("Drawing to import");
        setFixedHeight(130);
    }
    void show_paths(const Json &objects) {
        path_ = QPainterPath();
        for (const Json &object : objects)
            for (const Json &line : object.at("paths"))
                for (size_t i = 0; i < line.size(); ++i) {
                    const QPointF p(line.at(i).at(0).get<double>(), -line.at(i).at(1).get<double>());
                    if (i) path_.lineTo(p);
                    else path_.moveTo(p);
                }
        setVisible(!path_.isEmpty());
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(rect(), QColor("#f2f6f6"));
        const QRectF box = path_.boundingRect();
        const double margin = std::max(1.0, (box.width() + box.height()) * .03), scale = std::min(width() / (box.width() + 2 * margin), height() / (box.height() + 2 * margin));
        painter.translate(width() / 2.0, height() / 2.0);
        painter.scale(scale, scale);
        painter.translate(-box.center());
        QPen pen(QColor("#176a79"), 1);
        pen.setCosmetic(true);
        painter.setPen(pen);
        painter.drawPath(path_);
    }

private:
    QPainterPath path_;
};

QString bullets(const std::vector<std::string> &lines) {
    QStringList out;
    for (const std::string &line : lines) out << "\xE2\x80\xA2 " + text(line);
    return out.join('\n');
}

class Import : public QWidget {
public:
    explicit Import(Editor &editor) : editor_(editor), background_(this) {
        auto *column = new QVBoxLayout(this);
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        row->addWidget(push("exchange-source-file", "Choose file…", this, [this] {
            const QString file = QFileDialog::getOpenFileName(editor_.window(), "Import artwork and settings", QString(), "Artwork and settings (" + patterns().join(' ') + ")");
            if (!file.isEmpty()) editor_.open_file(file);
        }));
        row->addWidget(source_ = new QLabel("No file chosen"), 1);
        source_->setObjectName("import-source");
        source_->setWordWrap(true);
        auto *form = new_form();
        column->addLayout(form);
        add_row(form, "Laser S at 100%", power_ = number_field("import-max-s", 1, 100000, 1000, 0, 100));
        add_row(form, "Unitless DXF", unit_ = choice_field("import-unit", {{"mm", "Millimetres"}, {"in", "Inches"}}));
        pages_ = new QWidget;
        auto *pages = new_form(pages_);
        pages->setContentsMargins(0, 0, 0, 0);
        page_ = new QSpinBox;
        page_->setObjectName("import-pdf-page");
        page_->setRange(1, 100000);
        page_->setKeyboardTracking(false);
        add_row(pages, "PDF page", page_);
        pages->addRow(size_ = new QLabel);
        size_->setObjectName("import-pdf-size");
        column->addWidget(pages_);
        bundle_ = new QWidget;
        auto *members = new_form(bundle_);
        members->setContentsMargins(0, 0, 0, 0);
        add_row(members, "Bundle member", member_ = choice_field("import-member", {}));
        members->addRow(push("import-read-member", "Review selected member", this, [this] { read_member(); }));
        column->addWidget(bundle_);
        auto *buttons = new QHBoxLayout;
        column->addLayout(buttons);
        buttons->addWidget(push("import-inspect", "Review import", this, [this] { tried([this] { inspect(name_, bytes_); }); }));
        buttons->addWidget(push("import-example", "Try a sample", this, [this] {
            tried([this] {
                take("Practice badge.lbrn2",
                     R"(<LightBurnProject><CutSetting type="Cut"><index Value="1"/><name Value="Outline"/><speed Value="8"/><maxPower Value="35"/></CutSetting><Shape Type="Rect" CutIndex="1" W="30" H="18" Cr="3"><XForm>1 0 0 1 30 24</XForm></Shape></LightBurnProject>)");
            });
        }));
        review_ = new QWidget;
        auto *review = new QVBoxLayout(review_);
        review->setContentsMargins(0, 0, 0, 0);
        review->addWidget(summary_ = new QLabel);
        summary_->setObjectName("import-summary");
        summary_->setWordWrap(true);
        review->addWidget(drawing_ = new Outlines);
        notes_ = hint("");
        notes_->setObjectName("import-notes");
        review->addWidget(details_ = new Section("Conversion details", notes_, false));
        review->addWidget(commit_ = push("import-commit", "Add to project", this, [this] { commit(); }));
        column->addWidget(review_);
        status_ = new QLabel;
        status_->setObjectName("import-status");
        status_->setWordWrap(true);
        column->addWidget(status_);

        shelf_ = new QWidget;
        auto *shelf = new_form(shelf_);
        shelf->setContentsMargins(0, 0, 0, 0);
        auto *title = new QLabel("<b>Imported setup library</b>");
        shelf->addRow(title);
        add_row(shelf, "Setup", setup_ = choice_field("import-setup", {}));
        setup_info_ = hint("");
        setup_info_->setObjectName("import-setup-info");
        shelf->addRow(setup_info_);
        shelf->addRow(push("import-use", "Apply to workspace", this, [this] { use(); }));
        column->addWidget(shelf_);
        pages_->hide();
        clear();

        QObject::connect(power_, &QDoubleSpinBox::valueChanged, this, [this] { clear(); });
        QObject::connect(unit_, &QComboBox::activated, this, [this] { clear(); });
        QObject::connect(member_, &QComboBox::activated, this, [this] {
            ++revision_;
            draft_ = Json();
            review_->hide();
        });
        QObject::connect(page_, &QSpinBox::valueChanged, this, [this] {
            if (!showing_ && extension(name_) == "pdf") tried([this] { inspect(name_, bytes_); });
        });
        QObject::connect(setup_, &QComboBox::currentIndexChanged, this, [this] { show_setup(); });
        QObject::connect(&editor, &Editor::changed, this, [this] { show_shelf(); });
        QObject::connect(&editor, &Editor::document_replaced, this, [this] {
            clear();
            name_.clear();
            bytes_.clear();
            source_->setText("No file chosen");
            pages_->hide();
        });
        const std::pair<const char *, QStringList> kinds[] = {{"DXF drawing", {"*.dxf"}},
                                                              {"PDF drawing", {"*.pdf"}},
                                                              {"LightBurn artwork or settings", {"*.lbrn", "*.lbrn2", "*.clb", "*.lbdev", "*.lbprefs", "*.lbzip", "*.lbset", "*.settings"}},
                                                              {"G-code toolpath", {"*.nc", "*.ngc", "*.cnc", "*.tap", "*.gcode"}},
                                                              {"HP-GL plot", {"*.plt", "*.hpgl", "*.hpg"}},
                                                              {"LinuxCNC settings", {"*.ini"}}};
        for (const auto &kind : kinds) editor.add_import(kind.first, kind.second, [this](const QString &file) { open(file); });
    }

private:
    static QStringList patterns() {
        QStringList out;
        for (const char *kind : {"lbrn", "lbrn2", "lbdev", "lbprefs", "lbzip", "clb", "lbset", "settings", "dxf", "pdf", "nc", "ngc", "cnc", "tap", "gcode", "plt", "hpgl", "hpg", "ini"})
            out << QString("*.") + kind;
        return out;
    }
    void tried(const std::function<void()> &work) {
        try {
            work();
        } catch (const std::exception &e) {
            editor_.say(e.what(), true);
        }
    }
    void clear() {
        ++revision_;
        draft_ = Json();
        archive_.clear();
        bundle_->hide();
        review_->hide();
        status_->clear();
    }
    void open(const QString &file) {
        editor_.show_section("Import artwork and settings");
        if (QFileInfo(file).size() > 4000000) throw ValueError("Import files up to 4 MB");
        take(text(QFileInfo(file).fileName()), read_file(file));
    }
    void take(const std::string &name, const std::string &bytes) {
        name_ = name;
        bytes_ = bytes;
        source_->setText(text(name));
        showing_ = true;
        page_->setRange(1, 100000);
        page_->setValue(1);
        showing_ = false;
        inspect(name, bytes);
    }

    // Reads the file on another thread and shows what it would add.
    void inspect(const std::string &name, const std::string &bytes, bool member = false) {
        if (member) ++revision_, draft_ = Json(), review_->hide();
        else clear();
        if (name.empty()) throw ValueError("Choose a project, settings file or cutter program");
        const std::string kind = extension(name);
        const bool pdf = kind == "pdf";
        pages_->setVisible(pdf);
        size_->clear();
        status_->setText("Reading " + text(name) + "…");
        const auto encoded = [&bytes] { return QByteArray::fromStdString(bytes).toBase64().toStdString(); };
        std::function<Json()> work;
        Json request = Json::object();
        if (kind == "lbzip") {
            request["content"] = archive_ = encoded();
            work = [request] { return program_import_call("bundle-import", request); };
        } else if (pdf) {
            request["content"] = encoded();
            request["page"] = page_->value();
            work = [request] { return program_import_call("pdf-import", request); };
        } else if (std::find_if(std::begin(kPrograms), std::end(kPrograms), [&](const char *each) { return kind == each; }) != std::end(kPrograms)) {
            request["name"] = kind == "dxf" ? "drawing.dxf" : "program." + kind;
            request["text"] = valid_utf8(bytes);
            request["unit"] = text(unit_->currentData().toString());
            work = [request] { return program_import_call("program-import", request); };
        } else {
            work = [name, bytes, power = power_->value()] { return read_lightburn(name, bytes, power); };
        }
        background_.run(std::move(work), [this, name, kind, revision = revision_](const Json &answer) {
            if (revision != revision_) return;
            status_->clear();
            if (answer.contains("error")) return editor_.say(text(string_of(answer, "error")), true);
            tried([&] { kind == "lbzip" ? show_bundle(answer) : show_draft(name, answer, kind == "pdf"); });
        });
    }
    void show_bundle(const Json &answer) {
        const Json &files = answer.at("files");
        if (files.empty()) throw ValueError("No supported files in this bundle");
        member_->clear();
        for (const Json &row : files) member_->addItem(text(string_of(row, "name")), static_cast<int>(number_of(row, "index")));
        bundle_->show();
        status_->setText(QString("%1 supported members \xC2\xB7 %2 skipped").arg(files.size()).arg(number_of(answer, "skipped")));
    }
    void read_member() {
        if (archive_.empty()) return editor_.say("Open a bundle first", true);
        ++revision_;
        draft_ = Json();
        review_->hide();
        Json request = Json::object();
        request["content"] = archive_;
        request["index"] = member_->currentData().toInt();
        background_.run([request] { return program_import_call("bundle-import", request); },
                        [this, revision = revision_](const Json &answer) {
                            if (revision != revision_) return;
                            if (answer.contains("error")) return editor_.say(text(string_of(answer, "error")), true);
                            tried([&] { inspect(string_of(answer, "name"), string_of(answer, "text"), true); });
                        });
    }
    void show_draft(const std::string &name, const Json &draft, bool pdf) {
        if (pdf) {
            showing_ = true;
            page_->setMaximum(std::max(1, static_cast<int>(number_of(draft, "pageCount", 1))));
            showing_ = false;
            QStringList size;
            for (const Json &v : draft.at("pageSize")) size << QString::number(std::round(v.get<double>() * 100) / 100);
            size_->setText(QString("Page %1 of %2 \xC2\xB7 ").arg(number_of(draft, "page")).arg(number_of(draft, "pageCount")) + size.join(" \xC3\x97 ") + " mm");
        }
        draft_layers(draft, editor_.document().extras());
        const size_t objects = draft.at("objects").size();
        drawing_->show_paths(draft.at("objects"));
        summary_->setText(text(name) + QString(" \xC2\xB7 %1 objects \xC2\xB7 %2 layers \xC2\xB7 %3 setups").arg(objects).arg(draft.at("layers").size()).arg(draft.at("devices").size() + draft.at("presets").size()));
        std::vector<std::string> notes;
        if (objects) notes.push_back("New layers start with Output off. Review scale, orientation, head and settings in Layers before enabling output.");
        for (const Json &each : draft.at("warnings")) notes.push_back(each.get<std::string>());
        notes_->setText(bullets(notes));
        details_->setVisible(!notes.empty());
        draft_ = draft;
        commit_->setEnabled(!pdf || objects);
        review_->show();
        status_->setText(pdf && !objects ? "No supported paths on this page. Select another page or inspect Conversion details." : "Review ready.");
        editor_.say(status_->text());
    }
    void commit() {
        if (draft_.is_null()) return editor_.say("Review a source file first", true);
        const Json draft = draft_;
        const size_t objects = draft.at("objects").size(), setups = draft.at("devices").size() + draft.at("presets").size();
        if (!editor_.act([&] {
                Document &document = editor_.document();
                const std::vector<std::string> ids = new_ids("import_", draft_layers(draft, document.extras()));
                edit_within_file(
                    document, [&](Document::Parts &parts) { add_draft(parts.objects, parts.settings, parts.extras, draft, ids); }, "Import exceeds the portable project size limit");
                if (objects) editor_.select({document.objects().size() - 1});
            }))
            return;
        clear();
        status_->setText(QString("Added %1 objects and %2 setups.").arg(objects).arg(setups));
        editor_.say(status_->text() + (objects ? " Their layers have Output off: turn it on in Layers once they are reviewed." : ""));
    }

    // ---- the set-ups the project has kept from its imports
    const Json *setup() const {
        const int at = setup_->currentIndex();
        return at >= 0 && at < static_cast<int>(setups_.size()) ? &setups_.at(static_cast<size_t>(at)) : nullptr;
    }
    void show_shelf() {
        const Json kept = editor_.document().extra("importSetups");
        const Json now = kept.is_array() ? kept : Json::array();
        shelf_->setVisible(!now.empty());
        if (now == setups_) return;
        setups_ = now;
        setup_->clear();
        for (const Json &each : setups_) setup_->addItem(text(string_of(each, "name", "Setup")));
        show_setup();
    }
    void show_setup() { setup_info_->setText(setup() ? text(setup_text(*setup())) : QString()); }
    void use() {
        const Json *chosen = setup();
        if (!chosen) return editor_.say("Select a setup", true);
        if (editor_.act([&] { editor_.document().edit([&](Document::Parts &parts) { apply_setup(parts.settings, *chosen); }); }))
            editor_.say("Workspace updated. Review CAM and generate a new preview.");
    }

    Editor &editor_;
    QLabel *source_, *size_, *summary_, *notes_, *status_, *setup_info_;
    QDoubleSpinBox *power_;
    QComboBox *unit_, *member_, *setup_;
    QSpinBox *page_;
    QWidget *pages_, *bundle_, *review_, *shelf_;
    Section *details_;
    Outlines *drawing_;
    QPushButton *commit_;
    std::string name_, bytes_, archive_;
    Json draft_, setups_ = Json::array();
    unsigned revision_ = 0;
    bool showing_ = false;
    Background background_;
};

}  // namespace

QWidget *import_panel(Editor &editor) { return new Import(editor); }

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite
