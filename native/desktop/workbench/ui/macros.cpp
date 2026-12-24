// The macro library's window (cad-macros.js).
#include <QBoxLayout>
#include <QComboBox>
#include <QFileDialog>
#include <QFontDatabase>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTableWidget>
#include <algorithm>
#include <cmath>

#include "../../form.hpp"
#include "../core/commands.hpp"
#include "../core/macros.hpp"
#include "inside.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

using namespace workbench;

namespace {

const char *kStored = "cad-macros";

void write_macros(Editor &editor, const Json &macros) { editor.store().write(kStored, package_macros(macros)); }

QString name_of(const Json &macro) { return text(string_of(macro, "name")); }

double number_typed(const QString &typed, bool &right) {
    try {
        const std::vector<double> out = numeric({text(typed.trimmed())});
        right = std::fabs(out[0]) <= 100000;
        return out[0];
    } catch (const ValueError &) {
        right = false;
        return 0;
    }
}

}  // namespace

Json saved_macros(Editor &editor) {
    const Json file = editor.store().read(kStored);
    return file.is_null() ? starter_macros() : validate_library(file);
}

class MacroLibrary : public Beside {
public:
    explicit MacroLibrary(Editor &editor) : Beside(editor, "cad-macro-dialog", "CAD macros", {900, 640}) {
        auto *column = new QVBoxLayout(this);
        column->addWidget(hint("Reusable drawing commands and parametric models"));
        auto *split = new QSplitter;
        column->addWidget(split, 1);
        split->addWidget(library_side());
        split->addWidget(editor_side());
        split->setStretchFactor(1, 1);
        split->setSizes({250, 620});
        split->setChildrenCollapsible(false);
        status_ = new QLabel;
        status_->setObjectName("cad-macro-status");
        status_->setWordWrap(true);
        status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        column->addWidget(status_);
    }

    void begin() {
        if (isVisible()) return bring();
        QString warning;
        try {
            library_ = saved_macros(editor_);
        } catch (const std::exception &e) {
            library_ = Json::array();
            warning = QString("Cannot load the saved macro library. ") + e.what();
        }
        const Json *last = original_.is_null() ? nullptr : find_macro(library_, string_of(original_, "name"));
        const Json *first = find_macro(library_, "Drawing frame");
        search_->clear();
        load(last ? *last : first ? *first : library_.empty() ? Json() : library_.at(0));
        say(warning, !warning.isEmpty());
        bring();
        library_.empty() ? name_->setFocus() : list_->setFocus();
    }

    bool edited() const { return isVisible() && dirty(); }

    void run_draft() {
        act([this] {
            const Json draft = read_draft(true);
            say("Running “" + name_of(draft) + "”…");
            start(draft, [this](const QString &message, bool error) { say(message, error); });
        });
    }

    // Runs a macro with the library's buttons waiting for it.
    void start(const Json &macro, const Told &told) {
        if (busy_) throw ValueError("A macro is already running.");
        set_busy(true);
        run_macro(editor_, macro, [this, macro, told](const QString &message, bool error) {
            set_busy(false);
            told(message.isEmpty() ? "Ran “" + name_of(macro) + "”." : message, error);
        });
    }

    // For another part or an assistant: the same rules as Save, and an open draft is not lost.
    void save_given(const Json &macro, bool replace) {
        if (busy_) throw ValueError("Wait for the current macro to finish.");
        const Json checked = validate_macro(macro);
        const std::string name = string_of(checked, "name");
        Json entries = saved_macros(editor_);
        const bool editing = isVisible() && dirty();
        if (editing && (workbench::lower(string_of(original_, "name")) == workbench::lower(name) || workbench::lower(text(name_->text().trimmed())) == workbench::lower(name)))
            throw ValueError("This macro has unsaved edits in the editor.");
        const Json *existing = find_macro(entries, name);
        if (existing && !replace) throw ValueError("A macro with that name already exists.");
        put(entries, existing, checked);
        write_macros(editor_, entries);
        library_ = entries;
        if (!isVisible()) return;
        if (!editing && !original_.is_null() && workbench::lower(string_of(original_, "name")) == workbench::lower(name)) load(checked);
        else show_list();
    }

    void import_file(const QString &file) {
        act([&] {
            const Json incoming = parse_library(read_file(file, static_cast<qint64>(kMacroFile)));
            const Json merged = merge_macros(saved_macros(editor_), incoming);
            const Json &added = merged.at("added");
            if (added.empty()) return say("The selected file contains no new macros.");
            if (!may_discard()) return;
            write_macros(editor_, merged.at("macros"));
            library_ = merged.at("macros");
            search_->clear();
            load(added.at(0));
            say("Imported " + QString::number(added.size()) + (added.size() == 1 ? " macro." : " macros.") + " Conflicting names were kept as separate entries.");
        });
    }

    void export_file(const QString &file) {
        act([&] {
            const Json entries = saved_macros(editor_);
            write_file(file, package_macros(entries).dump());
            say("Exported " + QString::number(entries.size()) + " saved macros." + (dirty() ? " Save your draft to include its changes." : ""));
        });
    }

protected:
    void reject() override {  // the close button and Escape
        if (!busy_ && may_discard()) {
            baseline_ = fingerprint();
            QDialog::reject();
        }
    }
    void changeEvent(QEvent *event) override {
        Beside::changeEvent(event);
        // Another KerfKite window may have changed the library meanwhile.
        if (event->type() != QEvent::ActivationChange || !isActiveWindow() || !isVisible() || busy_) return;
        act([this] {
            Json now = saved_macros(editor_);
            if (now == library_) return;
            library_ = std::move(now);
            if (dirty()) {
                show_list();
                return say("Library changed in another window. Your draft is still open.");
            }
            const Json *same = original_.is_null() ? nullptr : find_macro(library_, string_of(original_, "name"));
            load(same ? *same : library_.empty() ? Json() : library_.at(0));
            say("Library refreshed.");
        });
    }

private:
    QWidget *library_side() {
        auto *side = new QWidget;
        auto *column = new QVBoxLayout(side);
        column->setContentsMargins(0, 0, 0, 0);
        search_ = new QLineEdit;
        search_->setObjectName("cad-macro-search");
        search_->setPlaceholderText("Search by name");
        search_->setAccessibleName("Find a saved macro");
        search_->setClearButtonEnabled(true);
        column->addWidget(search_);
        list_ = new QListWidget;
        list_->setObjectName("cad-macro-list");
        list_->setAccessibleName("Saved macros");
        column->addWidget(list_, 1);
        count_ = hint("");
        count_->setObjectName("cad-macro-count");
        column->addWidget(count_);
        auto *row = new QHBoxLayout;
        row->addWidget(push("cad-macro-new", "New macro", this, [this] {
            if (!may_discard()) return;
            search_->clear();
            load(Json());
            say("");
            name_->setFocus();
        }));
        row->addWidget(push("cad-macro-duplicate", "Duplicate", this, [this] { act([this] { duplicate(); }); }));
        column->addLayout(row);
        auto *files = new QHBoxLayout;
        files->addWidget(push("cad-macro-import", "Import JSON…", this, [this] {
            const QString chosen = QFileDialog::getOpenFileName(this, "Import macros", QString(), "Macro libraries (*.json)");
            if (!chosen.isEmpty()) import_file(chosen);
        }));
        files->addWidget(push("cad-macro-export", "Export library…", this, [this] {
            const QString chosen = QFileDialog::getSaveFileName(this, "Export the library", "kerfkite-cad-macros.json", "Macro libraries (*.json)");
            if (!chosen.isEmpty()) export_file(chosen);
        }));
        column->addLayout(files);
        column->addWidget(push("cad-macro-guide", "Macro authoring guide", this, [this] { open_guide(editor_, "CAD-MACROS"); }));
        QObject::connect(search_, &QLineEdit::textChanged, this, [this] { show_list(); });
        QObject::connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
            if (showing_ || row < 0) return;
            const Json *choice = find_macro(library_, text(list_->item(row)->text()));
            if (!choice || !may_discard()) return show_list();
            load(Json(*choice));
            say("");
        });
        return side;
    }

    QWidget *editor_side() {
        auto *side = new QWidget;
        auto *column = new QVBoxLayout(side);
        column->setContentsMargins(6, 0, 0, 0);
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        name_ = new QLineEdit;
        name_->setObjectName("cad-macro-name");
        name_->setMaxLength(64);
        name_->setPlaceholderText("Macro name");
        kind_ = choice_field("cad-macro-kind", {{"commands", "Drawing and view commands"}, {"scad", "OpenSCAD-style model"}});
        for (const auto &[label, field] : {std::pair<const char *, QWidget *>{"&Name", name_}, {"&Type", kind_}}) {
            auto *made = new QLabel(label);
            made->setBuddy(field);
            row->addWidget(made);
            row->addWidget(field, 1);
        }
        auto *source_label = new QLabel("&Source");
        column->addWidget(source_label);
        source_ = new QPlainTextEdit;
        source_->setObjectName("cad-macro-source");
        source_->setAccessibleName("Source");
        source_->setLineWrapMode(QPlainTextEdit::NoWrap);
        source_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        source_label->setBuddy(source_);
        column->addWidget(source_, 3);
        hint_ = hint("");
        hint_->setObjectName("cad-macro-source-hint");
        column->addWidget(hint_);
        auto *title = new QHBoxLayout;
        column->addLayout(title);
        title->addWidget(new QLabel("<b>Numeric parameters</b>"), 1);
        title->addWidget(add_ = push("cad-macro-param-add", "Add parameter", this, [this] {
            if (table_->rowCount() >= static_cast<int>(kMacroParameters)) return;
            add_row("", "");
            table_->setCurrentCell(table_->rowCount() - 1, 0);
            table_->setFocus();
            drafted();
        }));
        title->addWidget(drop_ = push("cad-macro-param-remove", "Remove parameter", this, [this] {
            if (table_->currentRow() < 0) return;
            table_->removeRow(table_->currentRow());
            drafted();
        }));
        table_ = new QTableWidget(0, 3);
        table_->setObjectName("cad-macro-params");
        table_->setAccessibleName("Numeric macro parameters");
        table_->setHorizontalHeaderLabels({"Name", "Saved default", "This run"});
        table_->horizontalHeaderItem(2)->setToolTip("Leave it empty to use the saved default.");
        table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table_->verticalHeader()->hide();
        table_->setMinimumHeight(110);
        column->addWidget(table_, 2);
        empty_ = hint("No parameters.");
        empty_->setObjectName("cad-macro-param-empty");
        column->addWidget(empty_);
        auto *foot = new QHBoxLayout;
        column->addLayout(foot);
        foot->addWidget(delete_ = push("cad-macro-delete", "Delete…", this, [this] { act([this] { remove(); }); }));
        foot->addWidget(dirty_ = hint(""), 1);
        dirty_->setObjectName("cad-macro-dirty");
        foot->addWidget(push("cad-macro-save", "Save macro", this, [this] { act([this] { save(); }); }));
        foot->addWidget(push("cad-macro-run", "Run macro", this, [this] { run_draft(); }));
        QObject::connect(name_, &QLineEdit::textChanged, this, [this] { drafted(); });
        QObject::connect(source_, &QPlainTextEdit::textChanged, this, [this] { drafted(); });
        QObject::connect(kind_, &QComboBox::currentIndexChanged, this, [this] { drafted(); });
        QObject::connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
            if (showing_) return;
            // The value of a run that is left empty is the default beside it.
            if (item->column() == 1) table_->item(item->row(), 2)->setToolTip("Empty: " + item->text());
            drafted();
        });
        QObject::connect(table_, &QTableWidget::currentCellChanged, this, [this] { drop_->setEnabled(!busy_ && table_->currentRow() >= 0); });
        return side;
    }

    void say(const QString &message, bool error = false) {
        status_->setText(message);
        status_->setProperty("error", error);
        status_->setStyleSheet(status_->styleSheet());
    }
    void act(const std::function<void()> &work) {
        try {
            work();
        } catch (const std::exception &e) {
            say(e.what(), true);
        }
    }

    void show_list() {
        const QString query = search_->text().trimmed();
        QStringList names;
        for (const Json &macro : library_)
            if (name_of(macro).contains(query, Qt::CaseInsensitive)) names << name_of(macro);
        std::sort(names.begin(), names.end(), [](const QString &a, const QString &b) { return a.localeAwareCompare(b) < 0; });
        showing_ = true;
        list_->clear();
        list_->addItems(names);
        list_->setCurrentRow(original_.is_null() ? -1 : static_cast<int>(names.indexOf(name_of(original_))));
        showing_ = false;
        count_->setText(QString::number(names.size()) + (names.size() == 1 ? " macro" : " macros") + (query.isEmpty() ? " on this computer" : " matching your search"));
    }

    void add_row(const QString &name, const QString &value) {
        const bool was = showing_;
        showing_ = true;
        const int row = table_->rowCount();
        table_->insertRow(row);
        table_->setItem(row, 0, new QTableWidgetItem(name));
        table_->setItem(row, 1, new QTableWidgetItem(value));
        table_->setItem(row, 2, new QTableWidgetItem);
        table_->item(row, 2)->setToolTip("Empty: " + value);
        showing_ = was;
    }

    // `macro`: null for a new one. One that is not saved yet stays marked as changed.
    void load(const Json &macro, bool saved = true) {
        original_ = saved ? macro : Json();
        showing_ = true;
        name_->setText(name_of(macro));
        kind_->setCurrentIndex(std::max(0, kind_->findData(text(string_of(macro, "kind", "commands")))));
        source_->setPlainText(text(string_of(macro, "source")));
        table_->setRowCount(0);
        if (!macro.is_null())
            for (const auto &item : macro.at("parameters").items()) add_row(text(std::string(item.key())), text(plain(item.value().get<double>(), 9)));
        showing_ = false;
        baseline_ = saved ? fingerprint() : QStringList{"not saved"};
        show_list();
        drafted();
    }

    QStringList fingerprint() const {
        QStringList out = {name_->text(), kind_->currentData().toString(), source_->toPlainText()};
        for (int row = 0; row < table_->rowCount(); ++row) out << table_->item(row, 0)->text() << table_->item(row, 1)->text();
        return out;
    }
    bool dirty() const { return fingerprint() != baseline_; }
    bool may_discard() { return !dirty() || editor_.ask_yes("Discard unsaved macro edits?"); }

    void drafted() {
        if (showing_) return;
        const int rows = table_->rowCount();
        empty_->setVisible(rows == 0);
        table_->setVisible(rows > 0);
        dirty_->setText(dirty() ? "Unsaved changes" : "");
        add_->setEnabled(!busy_ && rows < static_cast<int>(kMacroParameters));
        drop_->setEnabled(!busy_ && rows > 0 && table_->currentRow() >= 0);
        delete_->setEnabled(!busy_ && !original_.is_null());
        hint_->setText(kind_->currentData() == "commands" ? "One drawing or view command per line. Use {width} or $width for a parameter."
                                                          : "Use parameter names directly in the model, for example cube([width,20,5]);");
    }

    Json read_draft(bool for_run = false) {
        // A value still being typed counts.
        if (QWidget *field = table_->focusWidget(); field && field != table_) table_->setFocus();
        Json parameters = Json::object();
        for (int row = 0; row < table_->rowCount(); ++row) {
            const QString name = table_->item(row, 0)->text().trimmed(), base = table_->item(row, 1)->text(), run = table_->item(row, 2)->text();
            if (parameters.contains(text(name))) throw ValueError("Parameter “" + text(name) + "” appears more than once.");
            bool right = false;
            double value = number_typed(base, right);
            if (!right) throw ValueError("Enter a numeric default for " + (name.isEmpty() ? std::string("each parameter") : text(name)) + ".");
            if (for_run && !run.trimmed().isEmpty()) {
                value = number_typed(run, right);
                if (!right) throw ValueError("Enter a numeric run value for " + text(name) + ".");
            }
            parameters[text(name)] = value;
        }
        Json macro = Json::object();
        macro["name"] = text(name_->text());
        macro["kind"] = text(kind_->currentData().toString());
        macro["source"] = text(source_->toPlainText());
        macro["parameters"] = std::move(parameters);
        return validate_macro(macro);
    }

    // The saved macro this draft was opened from, or null; throws when it is no longer what it was.
    const Json *prior(const Json &entries) const {
        if (original_.is_null()) return nullptr;
        const Json *saved = find_macro(entries, string_of(original_, "name"));
        if (!saved || *saved != original_) throw ValueError("This macro changed in another window. Duplicate your edits or reopen the saved entry.");
        return saved;
    }
    static void put(Json &entries, const Json *place, const Json &macro) {
        if (!place) return entries.push_back(macro);
        for (Json &each : entries)
            if (&each == place) each = macro;
    }

    void save() {
        const Json macro = read_draft();
        Json entries = saved_macros(editor_);
        const Json *before = prior(entries), *conflict = find_macro(entries, string_of(macro, "name"));
        if (conflict && conflict != before) throw ValueError("A macro with that name already exists. Choose another name.");
        put(entries, before, macro);
        write_macros(editor_, entries);
        library_ = entries;
        // Saving keeps the defaults. The values being tried stay in the editor.
        QMap<QString, QString> trials;
        for (int row = 0; row < table_->rowCount(); ++row) trials[table_->item(row, 0)->text().trimmed()] = table_->item(row, 2)->text();
        search_->clear();
        load(macro);
        for (int row = 0; row < table_->rowCount(); ++row) table_->item(row, 2)->setText(trials.value(table_->item(row, 0)->text()));
        say("Saved “" + name_of(macro) + "” on this computer.");
    }

    void duplicate() {
        Json macro = read_draft();
        Json entries = saved_macros(editor_);
        entries.push_back(macro);
        macro["name"] = unique_name(string_of(macro, "name"), entries);
        search_->clear();
        load(macro, false);
        name_->setFocus();
        name_->selectAll();
        say("Choose a name and save this copy.");
    }

    void remove() {
        Json entries = saved_macros(editor_);
        const Json *before = prior(entries);
        if (!before) return;
        const QString name = name_of(*before);
        if (!editor_.ask_yes("Delete “" + name + "” from this library?" + (dirty() ? " Unsaved edits will also be discarded." : ""))) return;
        Json left = Json::array();
        size_t index = 0;
        for (const Json &each : entries) {
            if (&each == before) index = left.size();
            else left.push_back(each);
        }
        write_macros(editor_, left);
        library_ = left;
        search_->clear();
        load(left.empty() ? Json() : Json(left.at(std::min(index, left.size() - 1))));
        say("Deleted “" + name + "”.");
    }

    void set_busy(bool on) {
        busy_ = on;
        for (auto *button : findChildren<QPushButton *>()) button->setEnabled(!on);
        for (QWidget *field : {static_cast<QWidget *>(name_), static_cast<QWidget *>(kind_), static_cast<QWidget *>(source_), static_cast<QWidget *>(table_),
                               static_cast<QWidget *>(list_), static_cast<QWidget *>(search_)})
            field->setEnabled(!on);
        drafted();
    }

    Json library_ = Json::array(), original_;
    QStringList baseline_;
    bool busy_ = false, showing_ = false;
    QLineEdit *search_, *name_;
    QListWidget *list_;
    QComboBox *kind_;
    QPlainTextEdit *source_;
    QTableWidget *table_;
    QLabel *count_, *hint_, *empty_, *dirty_, *status_;
    QPushButton *add_, *drop_, *delete_;
};

namespace {
MacroLibrary &library(Editor &editor) {
    Inside &in = inside(editor);
    if (!in.macros) in.macros = new MacroLibrary(editor);
    return *in.macros;
}
}  // namespace

void open_macros(Editor &editor) { library(editor).begin(); }
void save_macro(Editor &editor, const Json &macro, bool replace) { library(editor).save_given(macro, replace); }

void run_saved_macro(Editor &editor, const std::string &name, const Json &parameters, const Told &told) {
    try {
        const Json macros = saved_macros(editor);
        const Json *found = find_macro(macros, name);
        if (!found) throw ValueError("No saved macro named “" + name + "”.");
        library(editor).start(with_values(*found, parameters), told);
    } catch (const std::exception &e) {
        told(e.what(), true);
    }
}

void add_macros(Editor &editor) {
    editor.add_action("Tools", "cad_macros", "CAD &macros…", QKeySequence(), [&editor] { open_macros(editor); });
    editor.add_draft([&editor] {
        const MacroLibrary *macros = inside(editor).macros;
        return QString(macros && macros->edited() ? "The CAD macro" : "");
    });
}

}  // namespace desktop
}  // namespace kerfkite
