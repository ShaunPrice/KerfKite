// The materials guide: what a stock is good for with a tool and an operation, two stocks side by side, and a notebook of
// the samples an operator has cut. It gives no feeds and changes no setting.
#include <QDate>
#include <QDateTime>
#include <QDialog>
#include <QFileDialog>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPrinter>
#include <QScrollArea>
#include <QSplitter>
#include <QTextDocument>
#include <QUuid>
#include <algorithm>
#include <map>

#include "../core/materials.hpp"
#include "kerfkite/errors.hpp"
#include "panels.hpp"
#include "printing.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

namespace {

const std::vector<std::pair<QString, QString>> kStatus = {{"candidate", "Sample candidate"}, {"conditional", "Conditional"}, {"avoid", "Avoid"}};
const std::map<std::string, QString> kVerdict = {
    {"candidate", "Candidate for a sample"}, {"conditional", "Check the requirements first"}, {"avoid", "Avoid this combination"}};
const std::vector<std::pair<QString, QString>> kResults = {{"adjust", "Needs adjustment"}, {"pass", "Passed inspection"}, {"reject", "Rejected"}};

QString named(const std::vector<std::pair<QString, QString>> &all, const std::string &id) {
    for (const auto &each : all)
        if (each.first == text(id)) return each.second;
    return QString();
}

// The operation in section, whatever the stock and the settings: outlines in a 200 by 88 drawing.
const struct Section2D {
    const char *tool, *operation, *stock, *edge, *cutter, *beam, *backing, *caption;
} kSections[] = {
    {"flat", "profile", "M8 48H91V78H8Z M109 48H192V78H109Z", "M91 48V78 M109 48V78", "M92 12H108V77H92Z", "", "",
     "A flat end mill follows the outline. A through profile separates the part from the surrounding stock."},
    {"flat", "pocket", "M8 48H64V65H136V48H192V78H8Z", "M64 48V65H136V48", "M119 12H135V64H119Z", "", "",
     "The cutter clears an enclosed area and leaves stock beneath a level floor."},
    {"flat", "engrave", "M8 48H92V55H108V48H192V78H8Z", "M92 48V55H108V48", "M93 12H107V54H93Z", "", "",
     "A shallow pass follows a line and leaves a flat-bottomed groove about one cutter wide."},
    {"flat", "relief", "M8 48H50V52H65V57H80V62H95V66H110V62H125V57H140V52H155V48H192V78H8Z", "M50 48V52H65V57H80V62H95V66H110V62H125V57H140V52H155V48",
     "M96 12H109V65H96Z", "", "", "Adjacent passes at different depths approximate a curved surface. A flat cutter can leave visible steps."},
    {"ball", "relief", "M8 48H46C65 48 75 70 94 65Q103 76 113 65C131 57 140 47 157 48H192V78H8Z", "M46 48C65 48 75 70 94 65Q103 76 113 65C131 57 140 47 157 48",
     "M94 12H112V61C112 73 94 73 94 61Z", "", "", "The rounded tool tip follows the relief. Adjacent passes can leave small ridges between them."},
    {"v", "engrave", "M8 48H86L100 65L114 48H192V78H8Z", "M86 48L100 65L114 48", "M88 12H112V38H122L100 64L78 38H88Z", "", "",
     "The V-shaped tip opens a wider groove as it travels deeper into the stock."},
    {"drill", "drill", "M8 46H90V61L100 67L110 61V46H192V78H8Z", "M90 46V61L100 67L110 61V46", "M90 9H110V61L100 67L90 61Z", "", "",
     "The tip reaches the programmed depth. The full-diameter bore ends higher up the conical point."},
    {"drill", "peck", "M8 46H90V61L100 67L110 61V46H192V78H8Z", "M90 46V61L100 67L110 61V46", "M90 8H110V27L100 33L90 27Z", "", "",
     "Between increments the drill returns to the clearance plane, then feeds to the next depth."},
    {"diode", "engrave", "M8 48H192V78H8Z", "M78 48H111", "M86 10H114V22L106 29H94L86 22Z", "M100 29V47", "",
     "The beam marks the exposed face while the body of the sheet stays intact."},
    {"diode", "cut", "M8 48H98L99 78H8Z M102 48H192V78H101Z", "M98 48L99 78 M102 48L101 78", "M86 10H114V22L106 29H94L86 22Z", "M100 29V77", "",
     "A narrow kerf passes through the sheet along the outline."},
    {"knife", "kiss", "M8 48H99V57H8Z M101 48H192V57H101Z", "M100 48V57", "M95 12H110V35L100 56L95 38Z", "", "M8 58H192V67H8Z",
     "The blade cuts the face film and adhesive. The liner underneath stays in one piece."},
    {"knife", "through", "M8 48H99V65H8Z M101 48H192V65H101Z", "M100 48V65", "M95 12H110V40L100 65L95 43Z", "", "M8 67H192V76H8Z",
     "The blade reaches the bottom of the stock. A sacrificial cutting surface supports it underneath."},
};

// The outlines above: M, L, H, V, Q, C and Z, all absolute.
QPainterPath outline(const char *text) {
    QPainterPath path;
    char command = 'M';
    double n[6];
    int have = 0;
    for (const char *at = text; *at;) {
        if (*at == ' ') {
            ++at;
            continue;
        }
        if (*at >= 'A' && *at <= 'Z') {
            command = *at++;
            have = 0;
            if (command == 'Z') path.closeSubpath();
            continue;
        }
        const char *end = at;
        while ((*end >= '0' && *end <= '9') || *end == '.') ++end;
        n[have++] = number_from(std::string(at, end));
        at = end;
        const QPointF now = path.currentPosition();
        const int wanted = command == 'H' || command == 'V' ? 1 : command == 'Q' ? 4 : command == 'C' ? 6 : 2;
        if (have < wanted) continue;
        have = 0;
        if (command == 'M')
            path.moveTo(n[0], n[1]);
        else if (command == 'L')
            path.lineTo(n[0], n[1]);
        else if (command == 'H')
            path.lineTo(n[0], now.y());
        else if (command == 'V')
            path.lineTo(now.x(), n[0]);
        else if (command == 'Q')
            path.quadTo(n[0], n[1], n[2], n[3]);
        else
            path.cubicTo(n[0], n[1], n[2], n[3], n[4], n[5]);
    }
    return path;
}

class Schematic : public QWidget {
public:
    Schematic() {
        setObjectName("guide-schematic");
        setMinimumHeight(150);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    bool show_section(const std::string &tool, const std::string &operation) {
        shown_ = nullptr;
        for (const Section2D &each : kSections)
            if (tool == each.tool && operation == each.operation) shown_ = &each;
        setAccessibleName(shown_ ? QString("Conceptual cross-section. ") + shown_->caption : QString());
        update();
        return shown_;
    }
    QString caption() const { return shown_ ? shown_->caption : ""; }

protected:
    void paintEvent(QPaintEvent *) override {
        if (!shown_) return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(rect(), QColor("#edf3f3"));
        const double scale = std::min(width() / 200.0, height() / 88.0);
        painter.translate((width() - 200 * scale) / 2, (height() - 88 * scale) / 2);
        painter.scale(scale, scale);
        const auto draw = [&painter](const char *path, const QBrush &fill, const QPen &pen) {
            painter.setBrush(fill);
            painter.setPen(pen);
            painter.drawPath(outline(path));
        };
        draw(shown_->backing, QColor("#b7cfcc"), QPen(QColor("#47796f"), 1.4));
        draw(shown_->stock, QColor("#e9d6ae"), QPen(Qt::NoPen));
        draw(shown_->stock, QBrush(QColor("#cfb787"), Qt::BDiagPattern), QPen(QColor("#856d48"), 1.1));
        draw(shown_->edge, Qt::NoBrush, QPen(QColor("#a54718"), 2.5));
        draw(shown_->cutter, QColor("#476670"), QPen(QColor("#223b43"), 1.4));
        draw(shown_->beam, Qt::NoBrush, QPen(QColor("#a54718"), 2, Qt::DashLine));
    }

private:
    const Section2D *shown_ = nullptr;
};

QLabel *paragraph(const char *name, bool strong = false) {
    auto *label = new QLabel;
    label->setObjectName(name);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (strong) label->setStyleSheet("font-weight:bold");
    return label;
}

QString plain(const QString &given) {  // to compare by: no case, no accents
    QString out;
    for (const QChar c : given.toLower().normalized(QString::NormalizationForm_D))
        if (c.category() != QChar::Mark_NonSpacing) out += c;
    return out.trimmed();
}

// ---- the sample notebook ---------------------------------------------------------------------------------------

class Notebook : public QWidget {
public:
    explicit Notebook(Editor &editor) : editor_(editor) {
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(0, 12, 0, 0);
        column->addWidget(heading("Sample notebook"));
        column->addWidget(scope_ = paragraph("sample-scope"));
        column->addWidget(hint("Stored on this computer. Export your notebook to take it to another machine."));
        form_ = new QWidget;
        QFormLayout *form = narrow_form(form_);
        form->setContentsMargins(0, 0, 0, 0);
        form->addRow(row_label("Stock, supplier or batch"), stock_ = line_field("sample-stock", "Stock, supplier or batch", "", 100));
        stock_->setPlaceholderText("e.g. birch ply, batch B");
        form->addRow(row_label("Measured thickness (mm)"), thickness_ = line_field("sample-thickness", "Measured thickness, mm", "", 12));
        form->addRow(row_label("Machine, tool and settings used"), settings_ = line_field("sample-settings", "Machine, tool and settings used", "", 300));
        form->addRow(row_label("Inspection result"), result_ = narrow_choice("sample-result", "Inspection result", kResults));
        form->addRow(row_label("Observations"), notes_ = new QPlainTextEdit);
        notes_->setObjectName("sample-notes");
        notes_->setAccessibleName("Observations");
        notes_->setPlaceholderText("Describe the edge, surface or backing after inspection.");
        notes_->setTabChangesFocus(true);
        notes_->setMaximumHeight(70);
        auto *row = new QHBoxLayout;
        form->addRow(row);
        row->addWidget(save_ = push("sample-save", "Save sample", this, [this] { save(); }));
        row->addWidget(cancel_ = push("sample-cancel", "Cancel edit", this, [this] { reset(); }));
        column->addWidget(form_);
        column->addWidget(avoid_ = paragraph("sample-avoid"));
        avoid_->setText("This combination is marked Avoid. Existing observations are available below.");
        entries_ = new QVBoxLayout;
        column->addLayout(entries_);
        row = new QHBoxLayout;
        column->addLayout(row);
        row->addWidget(push("sample-export", QString("Export notebook\xe2\x80\xa6"), this, [this] {
            const QString file = QFileDialog::getSaveFileName(this, "Export notebook", "kerfkite-material-samples.json", "KerfKite notebook (*.json)");
            if (!file.isEmpty()) attempt([&] { export_to(file); });
        }));
        row->addWidget(push("sample-import", QString("Import notebook\xe2\x80\xa6"), this, [this] {
            const QString file = QFileDialog::getOpenFileName(this, "Import notebook", QString(), "KerfKite notebook (*.json)");
            if (!file.isEmpty()) import(file);
        }));
        column->addWidget(status_ = paragraph("sample-status"));
        reset();
    }
    void show_for(const QString &words, const std::string &material, const std::string &tool, const std::string &operation, bool avoid) {
        scope_->setText(words);
        material_ = material;
        tool_ = tool;
        operation_ = operation;
        form_->setVisible(!avoid);
        avoid_->setVisible(avoid);
        may_edit_ = !avoid;
        status_->clear();
        reset();
        list();
    }
    void export_to(const QString &file) {
        const Json all = samples();
        write_file(file, notebook_file(all).dump());
        status_->setText(QString("Exported %1 samples from the whole notebook.").arg(all.size()));
    }
    void import(const QString &file) {
        try {
            Json all = samples();
            const size_t added = import_samples(all, Json::parse(read_file(file, 16000000)));
            keep(all);
            status_->setText(QString("Imported %1 samples. Kept existing entries.").arg(added));
        } catch (const std::exception &e) {
            status_->setText(QString("Import failed. ") + e.what());
        }
    }

private:
    void attempt(const std::function<void()> &work) {
        try {
            work();
        } catch (const std::exception &e) {
            status_->setText(e.what());
        }
    }
    Json samples() {
        const Json kept = editor_.store().read("material-samples"), *rows = member(kept, "samples");
        return rows && rows->is_array() ? *rows : Json::array();
    }
    void keep(const Json &all) {
        editor_.store().write("material-samples", notebook_file(all));
        list();
    }
    void reset() {
        editing_ = Json();
        for (QLineEdit *line : {stock_, thickness_, settings_}) line->clear();
        result_->setCurrentIndex(0);
        notes_->clear();
        save_->setText("Save sample");
        cancel_->hide();
    }
    void save() {
        attempt([&] {
            Json row = Json::object();
            const std::string thickness = trimmed(text(thickness_->text().replace(',', '.')));
            row["id"] = editing_.is_null() ? text(QUuid::createUuid().toString(QUuid::Id128)) : string_of(editing_, "id");
            row["date"] = editing_.is_null() ? text(QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd'T'HH:mm:ss.zzz'Z'")) : string_of(editing_, "date");
            row["material"] = material_;
            row["tool"] = tool_;
            row["operation"] = operation_;
            row["stock"] = trimmed(text(stock_->text()));
            row["thickness"] = thickness.empty() ? Json() : as_json(number_from(thickness));
            row["settings"] = trimmed(text(settings_->text()));
            row["result"] = text(result_->currentData().toString());
            row["notes"] = trimmed(text(notes_->toPlainText()));
            Json all = samples();
            save_sample(all, row, editing_);
            reset();
            keep(all);
            status_->setText("Sample saved on this computer.");
        });
    }
    void edit(const Json &row) {
        editing_ = row;
        stock_->setText(text(string_of(row, "stock")));
        thickness_->setText(row.at("thickness").is_null() ? QString() : text(number_text(number_of(row, "thickness"))));
        settings_->setText(text(string_of(row, "settings")));
        result_->setCurrentIndex(result_->findData(text(string_of(row, "result"))));
        notes_->setPlainText(text(string_of(row, "notes")));
        save_->setText("Save changes");
        cancel_->show();
        stock_->setFocus();
    }
    void remove(const Json &row) {
        if (!editor_.ask_yes("Delete this sample from your notebook?")) return;
        attempt([&] {
            Json kept = Json::array();
            for (const Json &each : samples())
                if (each.at("id") != row.at("id")) kept.push_back(each);
            if (!editing_.is_null() && editing_.at("id") == row.at("id")) reset();
            keep(kept);
            status_->setText("Sample deleted.");
        });
    }
    void list() {
        while (QLayoutItem *item = entries_->takeAt(0)) {
            if (item->widget()) {
                item->widget()->hide();
                item->widget()->deleteLater();
            }
            delete item;
        }
        std::vector<Json> rows;
        for (const Json &each : samples())
            if (string_of(each, "material") == material_ && string_of(each, "tool") == tool_ && string_of(each, "operation") == operation_)
                rows.push_back(each);
        std::stable_sort(rows.begin(), rows.end(), [](const Json &a, const Json &b) { return when(a) > when(b); });
        if (rows.empty()) entries_->addWidget(hint("No samples recorded for this selection."));
        for (const Json &row : rows) {
            auto *entry = new QFrame;
            entry->setObjectName("sample-entry");
            entry->setFrameShape(QFrame::StyledPanel);
            auto *column = new QVBoxLayout(entry);
            QStringList title{named(kResults, string_of(row, "result"))}, details{QLocale().toString(when(row).toLocalTime().date(), QLocale::ShortFormat)};
            if (!string_of(row, "stock").empty()) title << text(string_of(row, "stock"));
            if (!row.at("thickness").is_null()) title << text(number_text(number_of(row, "thickness"))) + " mm";
            if (!string_of(row, "settings").empty()) details << text(string_of(row, "settings"));
            const QString dot(" \xc2\xb7 ");
            for (const auto &[words, strong] : {std::pair{title.join(dot), true}, {details.join(dot), false}, {text(string_of(row, "notes")), false}}) {
                QLabel *line = paragraph("sample-line", strong);
                line->setText(words);
                column->addWidget(line);
            }
            auto *buttons = new QHBoxLayout;
            column->addLayout(buttons);
            if (may_edit_) buttons->addWidget(push("sample-edit", "Edit sample", this, [this, row] { edit(row); }));
            buttons->addWidget(push("sample-delete", "Delete sample", this, [this, row] { remove(row); }));
            buttons->addStretch(1);
            entries_->addWidget(entry);
        }
    }
    static QDateTime when(const Json &row) { return QDateTime::fromString(text(string_of(row, "date")), Qt::ISODateWithMs); }

    Editor &editor_;
    QLabel *scope_, *avoid_, *status_;
    QWidget *form_;
    QLineEdit *stock_, *thickness_, *settings_;
    QComboBox *result_;
    QPlainTextEdit *notes_;
    QPushButton *save_, *cancel_;
    QVBoxLayout *entries_;
    std::string material_, tool_, operation_;
    bool may_edit_ = true;
    Json editing_;
};

// ---- the guide -------------------------------------------------------------------------------------------------

class Guide : public QDialog {
public:
    explicit Guide(Editor &editor) : QDialog(editor.window()) {
        setObjectName("materials-guide");
        setWindowTitle("Materials guide");
        setModal(false);
        resize(980, 760);
        for (const Json &material : catalogue().at("materials")) materials_.push_back(&material);
        std::sort(materials_.begin(), materials_.end(), [](const Json *a, const Json *b) { return name_of(*a).compare(name_of(*b), Qt::CaseInsensitive) < 0; });
        auto *page = new QVBoxLayout(this);
        page->addWidget(hint("Choose a tool and operation to check stock suitability and plan a sample. The guide does not change the CAM settings."));
        auto *setup = new QHBoxLayout;
        page->addLayout(setup);
        std::vector<std::pair<QString, QString>> tools, status{{"all", "All ratings"}};
        for (const Json &tool : catalogue().at("tools")) tools.emplace_back(text(string_of(tool, "id")), text(string_of(tool, "label")));
        status.insert(status.end(), kStatus.begin(), kStatus.end());
        const auto choice = [](QHBoxLayout *row, const char *name, const QString &label, const std::vector<std::pair<QString, QString>> &values) {
            QComboBox *box = narrow_choice(name, label, values);
            row->addWidget(new QLabel(label));
            row->addWidget(box, 1);
            return box;
        };
        tool_ = choice(setup, "guide-tool", "Tool", tools);
        operation_ = choice(setup, "guide-operation", "Operation", {});
        auto *split = new QSplitter;
        page->addWidget(split, 1);

        auto *library = new QWidget;
        auto *column = new QVBoxLayout(library);
        column->setContentsMargins(0, 0, 0, 0);
        column->addWidget(heading("Material library"));
        search_ = line_field("guide-search", "Find a material", "", 100);
        search_->setPlaceholderText("Name or common term");
        search_->setClearButtonEnabled(true);
        column->addWidget(search_);
        QStringList families;
        for (const Json *each : materials_)
            if (const QString family = text(string_of(*each, "group")); !families.contains(family)) families << family;
        families.sort();
        std::vector<std::pair<QString, QString>> groups{{"all", "All families"}};
        for (const QString &each : families) groups.emplace_back(each, each);
        QFormLayout *filters = narrow_form();
        column->addLayout(filters);
        filters->addRow("Material family", group_ = narrow_choice("guide-group", "Material family", groups));
        filters->addRow("Suitability", status_ = narrow_choice("guide-status", "Suitability", status));
        auto *found = new QHBoxLayout;
        column->addLayout(found);
        found->addWidget(count_ = paragraph("guide-count"), 1);
        found->addWidget(reset_ = push("guide-reset", "Clear filters", this, [this] { clear_filters(); }));
        list_ = new QListWidget;
        list_->setObjectName("guide-material");
        list_->setAccessibleName("Matching materials");
        column->addWidget(list_, 1);
        split->addWidget(library);

        auto *detail = new QWidget;
        column = new QVBoxLayout(detail);
        empty_ = new QWidget;
        auto *nothing = new QVBoxLayout(empty_);
        nothing->addWidget(heading("No matching materials"));
        nothing->addWidget(hint("Try a different name or clear the filters to browse the catalogue for this tool."));
        nothing->addWidget(push("guide-empty-reset", "Show all materials", this, [this] { clear_filters(); }));
        column->addWidget(empty_);
        detail_ = new QWidget;
        column->addWidget(detail_);
        column->addStretch(1);
        column = new QVBoxLayout(detail_);
        column->setContentsMargins(0, 0, 0, 0);
        column->addWidget(family_ = paragraph("detail-family"));
        column->addWidget(title_ = paragraph("guide-title"));
        title_->setStyleSheet("font-size:20px;font-weight:bold");
        column->addWidget(description_ = paragraph("detail-description"));
        auto *verdict = new QFrame;
        verdict_ = verdict;
        verdict->setObjectName("guide-verdict");
        auto *box = new QVBoxLayout(verdict);
        box->addWidget(context_ = paragraph("verdict-context"));
        box->addWidget(judgement_ = paragraph("verdict-title", true));
        box->addWidget(advice_ = paragraph("guide-advice"));
        box->addWidget(summary_ = paragraph("guide-summary"));
        column->addWidget(verdict);
        column->addWidget(schematic_ = new Schematic);
        column->addWidget(caption_ = hint(""));
        caption_->setObjectName("schematic-caption");
        checklists_ = new QWidget;
        checklists_->setObjectName("guide-checklists");
        auto *lists = new QVBoxLayout(checklists_);
        lists->setContentsMargins(0, 0, 0, 0);
        lists->addWidget(heading("Before you begin"));
        lists->addWidget(setup_ = paragraph("guide-setup"));
        lists->addWidget(heading("What to check"));
        lists->addWidget(inspect_ = paragraph("guide-inspect"));
        column->addWidget(checklists_);
        column->addWidget(heading("References"));
        column->addWidget(sources_ = new QLabel);
        sources_->setObjectName("guide-sources");
        sources_->setWordWrap(true);
        sources_->setTextFormat(Qt::RichText);
        sources_->setOpenExternalLinks(true);
        column->addWidget(heading("Compare materials"));
        column->addWidget(hint("Second material for this tool and operation"));
        column->addWidget(compare_ = narrow_choice("guide-compare", "Second material for this tool and operation", {}));
        column->addWidget(comparison_ = new QLabel);
        comparison_->setObjectName("guide-comparison");
        comparison_->setWordWrap(true);
        comparison_->setTextFormat(Qt::RichText);
        column->addWidget(notebook_ = new Notebook(editor));
        auto *scroll = new QScrollArea;
        scroll->setWidget(detail);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        split->addWidget(scroll);
        split->setSizes({300, 680});
        split->setChildrenCollapsible(false);
        auto *foot = new QHBoxLayout;
        page->addLayout(foot);
        foot->addStretch(1);
        foot->addWidget(push("guide-print", QString("Print\xe2\x80\xa6"), this, [this] {
            const QString html = sheet();
            to_printer(this, "Materials guide", [html](QPagedPaintDevice &device) {
                QTextDocument document;
                document.setHtml(html);
                document.print(&device);
            });
        }));
        foot->addWidget(push("guide-close", "Close", this, [this] { close(); }));

        QObject::connect(tool_, &QComboBox::currentIndexChanged, this, [this] {
            if (showing_) return;
            show_operations(operation());
            filter();
        });
        for (QComboBox *each : {operation_, group_, status_})
            QObject::connect(each, &QComboBox::currentIndexChanged, this, [this] {
                if (!showing_) filter();
            });
        QObject::connect(search_, &QLineEdit::textChanged, this, [this] {
            if (!showing_) filter();
        });
        QObject::connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *item) {
            if (showing_ || !item) return;
            preferred_ = item->data(Qt::UserRole).toString();
            show_material();
        });
        QObject::connect(compare_, &QComboBox::currentIndexChanged, this, [this] {
            if (showing_) return;
            second_ = compare_->currentData().toString();
            show_comparison();
        });
    }
    void open(const std::string &tool, const std::string &operation) {
        showing_ = true;
        tool_->setCurrentIndex(std::max(0, tool_->findData(text(tool))));
        showing_ = false;
        show_operations(text(operation));
        if (preferred_.isEmpty())
            for (const Json &each : catalogue().at("materials"))
                if (assess(each, this->tool(), text(this->operation())).status == "candidate") {
                    preferred_ = text(string_of(each, "id"));
                    break;
                }
        filter();
        show();
        raise();
        activateWindow();
    }

private:
    static QString name_of(const Json &material) { return text(string_of(material, "name")); }
    std::string tool() const { return text(tool_->currentData().toString()); }
    QString operation() const { return operation_->currentData().toString(); }
    const Json *material(const QString &id) const {
        for (const Json *each : materials_)
            if (text(string_of(*each, "id")) == id) return each;
        return nullptr;
    }
    const Json *shown() const { return list_->currentItem() ? material(list_->currentItem()->data(Qt::UserRole).toString()) : nullptr; }

    void show_operations(const QString &preferred) {
        showing_ = true;
        operation_->clear();
        for (const Json &each : entry_of(catalogue().at("tools"), tool())->at("operations"))
            operation_->addItem(text(string_of(each, "label")), text(string_of(each, "id")));
        operation_->setCurrentIndex(std::max(0, operation_->findData(preferred)));
        showing_ = false;
    }
    void clear_filters() {
        showing_ = true;
        search_->clear();
        group_->setCurrentIndex(0);
        status_->setCurrentIndex(0);
        showing_ = false;
        filter();
        search_->setFocus();
    }
    void filter() {
        const QStringList terms = plain(search_->text()).split(' ', Qt::SkipEmptyParts);
        const QString group = group_->currentData().toString(), status = status_->currentData().toString(),
                      before = list_->currentItem() ? list_->currentItem()->data(Qt::UserRole).toString() : QString();
        showing_ = true;
        list_->clear();
        int row = -1, earlier = -1;
        for (const Json *each : materials_) {
            QString words = name_of(*each) + " " + text(string_of(*each, "group"));
            for (const Json &alias : each->at("aliases")) words += " " + text(alias.get<std::string>());
            words = plain(words);
            if ((group != "all" && group != text(string_of(*each, "group"))) ||
                (status != "all" && status != text(assess(*each, tool(), text(operation())).status)) ||
                !std::all_of(terms.begin(), terms.end(), [&](const QString &term) { return words.contains(term); }))
                continue;
            auto *item = new QListWidgetItem(name_of(*each), list_);
            const QString id = text(string_of(*each, "id"));
            item->setData(Qt::UserRole, id);
            if (id == preferred_) row = list_->count() - 1;
            if (id == before) earlier = list_->count() - 1;
        }
        if (list_->count()) list_->setCurrentRow(row >= 0 ? row : std::max(0, earlier));
        showing_ = false;
        reset_->setEnabled(!search_->text().isEmpty() || group != "all" || status != "all");
        count_->setText(QString("%1 of %2").arg(list_->count()).arg(materials_.size()));
        empty_->setVisible(!list_->count());
        detail_->setVisible(list_->count());
        show_material();
    }
    void show_material() {
        const Json *material = shown();
        if (!material) return;
        const Assessment found = assess(*material, tool(), text(operation()));
        const bool avoid = found.status == "avoid";
        family_->setText(text(string_of(*material, "group")));
        title_->setText(name_of(*material));
        description_->setText(text(string_of(*material, "description")));
        verdict_->setProperty("status", text(found.status));
        verdict_->setStyleSheet(avoid                           ? "QFrame#guide-verdict{background:#fdeeee;border:1px solid #dcb5b5;border-radius:4px}"
                                : found.status == "conditional" ? "QFrame#guide-verdict{background:#fff5e6;border:1px solid #e5c08d;border-radius:4px}"
                                                                : "QFrame#guide-verdict{background:#e8f4ee;border:1px solid #9cc8b2;border-radius:4px}");
        context_->setText(tool_->currentText() + QString(" \xc2\xb7 ") + operation_->currentText());
        judgement_->setText(kVerdict.at(found.status));
        advice_->setText(text(found.advice));
        const std::string summary = string_of(*found.entry, "summary");
        summary_->setText(text(summary));
        summary_->setVisible(!avoid && found.advice != summary);
        // The stock can suit the tool for another operation: that one's setup is not shown.
        checklists_->setVisible(!(avoid && string_of(*found.entry, "status") != "avoid"));
        const bool drawn = schematic_->show_section(tool(), text(operation())) && !avoid;
        schematic_->setVisible(drawn);
        caption_->setVisible(drawn);
        caption_->setText("Conceptual cross-section. " + schematic_->caption());
        setup_->setText(points(found.entry->at("setup")));
        inspect_->setText(points(found.entry->at("inspect")));
        QString links;
        for (const Json &id : found.entry->at("sources")) {
            const Json &source = catalogue().at("sources").at(id.get<std::string>());
            links += "<p style=\"margin:2px 0\"><a href=\"" + text(string_of(source, "url")).toHtmlEscaped() + "\">" +
                     text(string_of(source, "title")).toHtmlEscaped() + "</a></p>";
        }
        sources_->setText(links);
        const QString id = text(string_of(*material, "id"));
        if (second_ == id) second_.clear();
        showing_ = true;
        compare_->clear();
        compare_->addItem("Choose a material to compare", QString());
        for (const Json *each : materials_)
            if (each != material) compare_->addItem(name_of(*each), text(string_of(*each, "id")));
        compare_->setCurrentIndex(std::max(0, compare_->findData(second_)));
        showing_ = false;
        show_comparison();
        notebook_->show_for(name_of(*material) + QString(" \xc2\xb7 ") + context_->text(), text(id), tool(), text(operation()), avoid);
    }
    static QString points(const Json &rows) {
        QStringList out;
        for (const Json &each : rows) out << QString("\xe2\x80\xa2 ") + text(each.get<std::string>());
        return out.join('\n');
    }
    QString card(const Json &material) const {
        const Assessment found = assess(material, tool(), text(operation()));
        const std::string summary = string_of(*found.entry, "summary");
        QString out =
            "<b>" + name_of(material).toHtmlEscaped() + "</b><br><i>" + named(kStatus, found.status) + "</i><br>" + text(found.advice).toHtmlEscaped();
        if (found.status != "avoid" && summary != found.advice) out += "<br>" + text(summary).toHtmlEscaped();
        return out;
    }
    void show_comparison() {
        const Json *first = shown(), *second = material(second_);
        const bool both = first && second && first != second;
        comparison_->setVisible(both);
        comparison_->setText(both ? "<table width=\"100%\" cellpadding=\"6\"><tr><td width=\"50%\" valign=\"top\">" + card(*first) +
                                        "</td><td width=\"50%\" valign=\"top\">" + card(*second) + "</td></tr></table>"
                                  : QString());
    }
    // The page for the workshop wall.
    QString sheet() const {
        QString out = "<h2>" + title_->text().toHtmlEscaped() + "</h2><p>" + description_->text().toHtmlEscaped() + "</p><h3>" +
                      context_->text().toHtmlEscaped() + ": " + judgement_->text() + "</h3><p>" + advice_->text().toHtmlEscaped() + "</p>";
        if (!summary_->isHidden()) out += "<p>" + summary_->text().toHtmlEscaped() + "</p>";
        if (!checklists_->isHidden())
            for (const auto &[title, words] : {std::pair{"Before you begin", setup_}, {"What to check", inspect_}})
                out += "<h3>" + QString(title) + "</h3><p>" + words->text().toHtmlEscaped().replace('\n', "<br>") + "</p>";
        return out + "<h3>References</h3>" + sources_->text() + comparison_->text();
    }

    std::vector<const Json *> materials_;
    QComboBox *tool_, *operation_, *group_, *status_, *compare_;
    QLineEdit *search_;
    QListWidget *list_;
    QPushButton *reset_;
    QWidget *empty_, *detail_, *verdict_, *checklists_;
    QLabel *count_, *family_, *title_, *description_, *context_, *judgement_, *advice_, *summary_, *caption_, *setup_, *inspect_, *sources_, *comparison_;
    Schematic *schematic_;
    Notebook *notebook_;
    QString preferred_, second_;
    bool showing_ = false;
};

}  // namespace

void show_materials_guide(Editor &editor, const std::string &tool, const std::string &operation) {
    auto *guide = static_cast<Guide *>(editor.window()->findChild<QDialog *>("materials-guide"));
    if (!guide) guide = new Guide(editor);
    guide->open(tool, operation);
}

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
