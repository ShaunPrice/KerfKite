// The open project's name, the library of saved projects on this computer, and the recovery draft.
#include <QAction>
#include <QBoxLayout>
#include <QCryptographicHash>
#include <QDateTime>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QTimer>
#include <memory>
#include <set>

#include "../../form.hpp"
#include "../core/library.hpp"
#include "../core/script_text.hpp"
#include "common.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

namespace {

constexpr int kDraftDelay = 1500;  // milliseconds after the last change
const char *kIndex = "library", *kRow = "library-", *kDraft = "recovery-draft", *kDraftState = "recovery-state";

QString row_file(const std::string &id) {  // an id may hold what no file name can
    return kRow + QString::fromLatin1(QCryptographicHash::hash(QByteArray::fromStdString(id), QCryptographicHash::Sha256).toHex().left(40));
}

QString time_label(const std::string &saved) {
    const QDateTime at = QDateTime::fromString(text(saved), Qt::ISODateWithMs);
    return at.isValid() ? QLocale().toString(at.toLocalTime(), QLocale::ShortFormat) : "Save date unavailable";
}

class Projects : public QWidget {
public:
    explicit Projects(Editor &editor) : editor_(editor), folder_(editor.store().folder()), background_(this) {
        auto *column = new QVBoxLayout(this);
        auto *form = new_form();
        column->addLayout(form);
        name_ = new QLineEdit;
        name_->setObjectName("projectName");
        name_->setMaxLength(100);
        name_->setPlaceholderText("Untitled project");
        add_row(form, "Project name", name_);
        QObject::connect(name_, &QLineEdit::textEdited, this, [this] {
            Json metadata = editor_.document().metadata();
            metadata["name"] = current_name();
            editor_.act([&] { editor_.document().set_metadata(std::move(metadata)); });
        });
        auto *grid = new QGridLayout;
        column->addLayout(grid);
        const auto trigger = [this](const char *action) {
            return [this, action] {
                if (auto *found = editor_.window()->findChild<QAction *>(action)) found->trigger();
            };
        };
        grid->addWidget(push("projectSaveLibrary", "Save to library", this, [this] { save(false); }), 0, 0);
        grid->addWidget(push("projectDuplicate", "Save as a copy", this, [this] { save(true); }), 0, 1);
        grid->addWidget(push("projectDownload", "Save file…", this, trigger("save_as")), 1, 0);
        grid->addWidget(push("loadProject", "Open file…", this, trigger("open")), 1, 1);
        grid->addWidget(push("projectNew", "New project", this, trigger("new")), 2, 0);
        grid->addWidget(push("demo", "Load example", this, [this] { load_example(editor_); }), 2, 1);

        search_ = new QLineEdit;
        search_->setObjectName("projectSearch");
        search_->setPlaceholderText("Search by name");
        search_->setClearButtonEnabled(true);
        auto *find = new_form();
        column->addLayout(find);
        add_row(find, "Find projects", search_);
        QObject::connect(search_, &QLineEdit::textChanged, this, [this] { list(); });
        list_ = new QListWidget;
        list_->setObjectName("projectList");
        list_->setAccessibleName("Saved projects");
        list_->setFixedHeight(130);
        column->addWidget(list_);
        QObject::connect(list_, &QListWidget::currentRowChanged, this, [this] { show_row(); });
        QObject::connect(list_, &QListWidget::itemActivated, this, [this] { open(-1); });
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        row->addWidget(open_ = push("projectOpen", "Open", this, [this] { open(-1); }));
        row->addWidget(delete_ = push("projectDelete", "Delete", this, [this] { remove(); }));
        column->addWidget(revisions_ = choice_field("projectRevisions", {}));
        QObject::connect(revisions_, &QComboBox::activated, this, [this](int index) {
            if (index > 0) open(index - 1);
            revisions_->setCurrentIndex(0);
        });
        column->addWidget(push("projectRecover", "Recover latest draft", this, [this] { recover(); }));
        status_ = hint("");
        status_->setObjectName("projectLibraryStatus");
        column->addWidget(status_);
        column->addWidget(hint("This library stays in your user account on this computer. Save a project file for backup or another computer."));

        timer_ = new QTimer(this);
        timer_->setSingleShot(true);
        QObject::connect(timer_, &QTimer::timeout, this, [this] { draft(); });
        QObject::connect(&editor, &Editor::changed, this, [this] { changed(); });
        QObject::connect(&editor, &Editor::document_replaced, this, [this] { ++project_; });
        QObject::connect(&editor, &Editor::leaving, this, [this] {
            // What was in it is saved, or left on purpose: its draft is no longer offered aloud. A log-out or a signal
            // ends the program without this.
            timer_->stop();
            if (outstanding_) settle();
            outstanding_ = false;
        });
        // Once the window is there: what it says as it opens would cover this.
        QTimer::singleShot(0, this, [this] { begin(); });
    }

private:
    std::string current_name() const {
        Json metadata = Json::object(), document = Json::object();
        metadata["name"] = text(name_->text());
        document["metadata"] = std::move(metadata);
        return project_name(document);
    }
    void failure(const std::string &why) {
        status_->setText("Storage on this computer is unavailable: " + text(why) + " You can still save a project file.");
        editor_.say("Could not save on this computer. Save a project file to keep a copy.", true);
    }

    // ---- the recovery draft
    void changed() {
        const Document &document = editor_.document();
        const std::string name = document.name();
        if (current_name() != (name.empty() ? "Untitled project" : name)) name_->setText(text(name));
        if (!document.modified()) {
            timer_->stop();
            seen_ = Json();
            if (outstanding_) settle();
            outstanding_ = false;
            return;
        }
        // What is kept beside the drawing (its name, a quote) may change without the drawing's own count.
        Json now = Json::array({Json(document.revision()), document.metadata(), document.extras()});
        if (now == seen_) return;
        seen_ = std::move(now);
        timer_->start(kDraftDelay);
    }
    void draft() {
        if (!editor_.document().modified()) return;
        const std::string saved = now_text();
        const auto copy = std::make_shared<Document>(editor_.document().copy());
        outstanding_ = true;
        // A draft an earlier session left and nobody has looked at is not written over: it goes to the library.
        const std::string spare = unseen_ ? new_ids("", 1).front() : std::string();
        unseen_ = false;
        background_.run(
            [copy, saved, spare, folder = folder_] {
                Json state = Json::object(), row = Json::object(), out = Json::object();
                state["saved"] = saved;
                row["saved"] = saved;
                row["document"] = copy->content();
                for (const char *made : {"paths", "operations", "path_depths", "path_powers"}) row["document"]["settings"].erase(made);  // from the drawing, each time
                check_portable(row.at("document").dump().size());
                Store store(folder);
                const Json before = spare.empty() ? Json() : store.read(kDraft);
                if (before.is_object() && before.contains("document")) {
                    Json document = before.at("document"), metadata = Json::object();
                    metadata["name"] = project_name(document) + " (recovered)";
                    document["metadata"] = std::move(metadata);
                    const Json kept = saved_row(Json(), std::move(document), spare, string_of(before, "saved"), false);
                    store.write(row_file(spare), kept);
                    out["kept"] = row_summary(kept);
                }
                store.write(kDraftState, state);
                store.write(kDraft, row);
                return out;
            },
            [this, waits = !spare.empty()](const Json &answer) {
                if (answer.contains("error")) {
                    if (waits) unseen_ = true, outstanding_ = false;  // the earlier session's draft is still the one there
                    return failure(string_of(answer, "error"));
                }
                if (answer.contains("kept")) {
                    Json rows = rows_;
                    rows.push_back(answer.at("kept"));
                    keep(std::move(rows));
                    editor_.say("The recovery draft of the session before is in the library now, as \xE2\x80\x9C" + text(string_of(answer.at("kept"), "name")) + "\xE2\x80\x9D.");
                }
                status_->setText("Recovery draft saved \xC2\xB7 " + QLocale().toString(QTime::currentTime(), QLocale::ShortFormat));
            });
    }
    void settle() {
        background_.run(
            [folder = folder_] {
                Store store(folder);
                Json state = store.read(kDraftState);
                if (!state.is_object()) return Json();
                state["settled"] = true;
                store.write(kDraftState, state);
                return Json();
            },
            [](const Json &) {});
    }
    void recover() {
        const Json row = editor_.store().read(kDraft);
        if (!row.is_object() || !row.contains("document")) return editor_.say("No recovery draft is stored on this computer", true);
        const Json &document = row.at("document");
        const QString when = time_label(string_of(row, "saved"));
        if (!editor_.open_project(document.dump(), "Recovered the draft from " + when + ". Save the project to keep it.")) return;
        unseen_ = false;
        Json metadata = editor_.document().metadata();
        metadata["name"] = project_name(document);
        metadata["modified"] = now_text();
        editor_.act([&] { editor_.document().set_metadata(std::move(metadata)); });  // not saved anywhere yet
    }

    // ---- the library
    void begin() {
        const Json state = editor_.store().read(kDraftState);
        const bool any = editor_.store().names(kDraft).contains(kDraft);
        const QString when = time_label(string_of(state, "saved"));
        status_->setText(any ? "A recovery draft is available from " + when + ". Use Recover latest draft to inspect it."
                             : QString("Local project library ready. Save project files for portable backups."));
        unseen_ = any && !bool_of(state, "settled") && !outstanding_;
        if (unseen_)
            editor_.say("KerfKite closed before the last changes were saved. A recovery draft from " + when + " is under Projects, Recover latest draft.");
        const Json index = editor_.store().read(kIndex);
        rows_ = Json::array();
        const auto sound = [](const Json &row) {
            if (string_of(row, "id").empty() || !row.contains("revisions") || !row.at("revisions").is_array()) return false;
            for (const Json &saved : row.at("revisions"))
                if (!saved.is_string()) return false;
            return true;
        };
        if (index.is_array())
            for (const Json &row : index)
                if (sound(row)) rows_.push_back(row);  // one that is damaged is made again below
        list();
        std::set<QString> known;
        for (const Json &row : rows_) known.insert(row_file(string_of(row, "id")));
        const QStringList there = editor_.store().names(kRow);
        if (std::set<QString>(there.begin(), there.end()) == known) return;
        background_.run(  // the list was lost, or a save was cut short: it is made again from the saves themselves
            [there, folder = folder_] {
                Store store(folder);
                Json rows = Json::array();
                for (const QString &name : there) {
                    const Json row = store.read(name);
                    if (row_file(string_of(row, "id")) == name) rows.push_back(row_summary(row));
                }
                return rows;
            },
            [this](const Json &rows) {
                if (rows.is_array()) keep(rows);
            });
    }
    void keep(Json rows) {
        rows_ = std::move(rows);
        list();
        try {
            editor_.store().write(kIndex, rows_);
        } catch (const std::exception &e) {
            failure(e.what());
        }
    }
    Json without(const std::string &id) const {
        Json out = Json::array();
        for (const Json &row : rows_)
            if (string_of(row, "id") != id) out.push_back(row);
        return out;
    }
    void list() {
        const std::string chosen = list_->currentItem() ? text(list_->currentItem()->data(Qt::UserRole).toString()) : std::string();
        shown_ = listed(rows_, text(search_->text()));
        list_->clear();
        for (const Json &row : shown_) {
            auto *item = new QListWidgetItem(text(string_of(row, "name")) + " \xC2\xB7 " + time_label(string_of(row, "saved")), list_);
            item->setData(Qt::UserRole, text(string_of(row, "id")));
            if (string_of(row, "id") == chosen) list_->setCurrentItem(item);
        }
        if (shown_.empty()) {
            auto *none = new QListWidgetItem(rows_.empty() ? "No saved projects yet." : "No matching saved projects.", list_);
            none->setFlags(Qt::NoItemFlags);
        }
        show_row();
    }
    const Json *row() const {
        const int at = list_->currentRow();
        return at >= 0 && at < static_cast<int>(shown_.size()) ? &shown_.at(static_cast<size_t>(at)) : nullptr;
    }
    void show_row() {
        const Json *chosen = row();
        open_->setEnabled(chosen);
        delete_->setEnabled(chosen);
        revisions_->clear();
        revisions_->addItem("Choose older revision");
        if (chosen)
            for (const Json &saved : chosen->at("revisions")) revisions_->addItem(time_label(saved.get<std::string>()));
        revisions_->setEnabled(revisions_->count() > 1);
        revisions_->setAccessibleName(chosen ? "Saved revisions for " + text(string_of(*chosen, "name")) : QString("Saved revisions"));
    }
    void save(bool copy) {
        emit editor_.settling();
        const Document &document = editor_.document();
        const std::string old = project_id(document.metadata()), id = copy || old.empty() ? new_ids("", 1).front() : old, name = current_name(), now = now_text();
        const auto held = std::make_shared<Document>(document.copy());
        const unsigned long long revision = document.revision();
        status_->setText("Saving…");
        background_.run(
            [held, id, now, copy, name, folder = folder_] {
                Store store(folder);
                const QString file = row_file(id);
                Json content = held->content();
                if (!content.at("metadata").is_object()) content["metadata"] = Json::object();
                content["metadata"]["name"] = name;
                const Json row = saved_row(store.read(file), std::move(content), id, now, copy);
                check_portable(row.at("document").dump().size());
                store.write(file, row);
                Json out = Json::object();
                out["metadata"] = row.at("document").at("metadata");
                out["summary"] = row_summary(row);
                return out;
            },
            [this, id, name, revision, held, project = project_](const Json &answer) {
                if (answer.contains("error")) return failure(string_of(answer, "error"));
                Json rows = without(id);
                rows.push_back(answer.at("summary"));
                keep(std::move(rows));
                const QString saved = text(string_of(answer.at("summary"), "name"));
                status_->setText("Saved \xE2\x80\x9C" + saved + "\xE2\x80\x9D on this computer. Up to five earlier saves are retained.");
                if (project != project_) return;  // another project is open by now
                Document &document = editor_.document();
                Json metadata = document.metadata();
                const bool same = document.revision() == revision && current_name() == name && document.extras() == held->extras();
                const std::string shown = current_name();
                for (const auto &item : answer.at("metadata").items()) metadata[item.key()] = item.value();
                if (shown != name) metadata["name"] = shown;
                editor_.act([&] {
                    document.set_metadata(std::move(metadata));
                    // What was changed since is still to be saved, and so is a project file that is open.
                    if (same && editor_.file().isEmpty()) document.mark_saved();
                });
                editor_.say("Saved \xE2\x80\x9C" + saved + "\xE2\x80\x9D in the library on this computer." +
                            (editor_.file().isEmpty() ? QString() : QString(" Its project file is not changed.")));
            });
    }
    void open(int revision) {
        const Json *chosen = row();
        if (!chosen) return;
        const std::string id = string_of(*chosen, "id"), name = string_of(*chosen, "name"), saved = revision < 0 ? "" : chosen->at("revisions").at(static_cast<size_t>(revision)).get<std::string>();
        background_.run(
            [id, saved, revision, folder = folder_] {
                Json out = Json::object();
                out["text"] = saved_document(Store(folder).read(row_file(id)), revision, saved).dump();
                return out;
            },
            [this, name, saved](const Json &answer) {
                if (answer.contains("error")) return editor_.say(text(string_of(answer, "error")), true);
                editor_.open_project(answer.at("text").get<std::string>(), "Opened \xE2\x80\x9C" + text(name) + "\xE2\x80\x9D" + (saved.empty() ? QString(".") : ", as saved " + time_label(saved) + "."));
            });
    }
    void remove() {
        const Json *chosen = row();
        if (!chosen) return;
        const std::string id = string_of(*chosen, "id");
        const QString name = text(string_of(*chosen, "name"));
        if (!editor_.ask_yes("Delete \xE2\x80\x9C" + name + "\xE2\x80\x9D and its saved revisions from this computer?")) return;
        background_.run([id, folder = folder_] { return Store(folder).remove(row_file(id)), Json(); },
                        [this, id, name](const Json &answer) {
                            if (answer.is_object()) return failure(string_of(answer, "error"));
                            keep(without(id));
                            status_->setText("Deleted \xE2\x80\x9C" + name + "\xE2\x80\x9D.");
                        });
    }

    Editor &editor_;
    QString folder_;  // the store itself may be gone before this panel is
    QLineEdit *name_, *search_;
    QListWidget *list_;
    QPushButton *open_, *delete_;
    QComboBox *revisions_;
    QLabel *status_;
    QTimer *timer_;
    Json rows_ = Json::array(), shown_ = Json::array();
    Json seen_;                 // what the last draft, or the one that is due, is of
    bool unseen_ = false;       // a draft is there from a session that did not end as it should
    bool outstanding_ = false;  // this session has written a draft of what is not saved
    unsigned project_ = 0;
    Background background_;
};

}  // namespace

QWidget *projects_panel(Editor &editor) { return new Projects(editor); }

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite
