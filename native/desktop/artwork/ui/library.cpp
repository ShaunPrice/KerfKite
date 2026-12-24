#include "library.hpp"

#include <QBoxLayout>
#include <QFormLayout>
#include <QInputDialog>
#include <QListWidget>
#include <QPainter>
#include <algorithm>

#include "../../form.hpp"
#include "fonts.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

namespace {

const char kStored[] = "template-library";
constexpr int kPage = 36, kPicture = 112;

QPixmap picture(const Outlines &paths, double aspect, double ratio) {
    const double shape = aspect > 0 ? aspect : 1, side = kPicture - 12;
    const double width = shape >= 1 ? side : side * shape, height = shape >= 1 ? side / shape : side;
    QPixmap out(QSize(kPicture, kPicture) * ratio);
    out.setDevicePixelRatio(ratio);
    out.fill(Qt::white);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing);
    QPen pen(QColor("#176a9a"), 1.1);
    pen.setCosmetic(true);
    const QTransform place = QTransform::fromTranslate((kPicture - width) / 2, (kPicture + height) / 2).scale(width / 100, -height / 100);
    painter.strokePath(place.map(drawn(paths)), pen);
    return out;
}

}  // namespace

// ---- the library ----------------------------------------------------------------------------------------------

Library::Library(Store &store) : store_(store), catalogue_(bundled("templates.bin")) {
    try {
        kept_ = checked_library(store_.read(kStored), new_id);
    } catch (const std::exception &e) {
        kept_ = checked_library(Json(), new_id);
        problem_ = std::string("Saved template library could not be read: ") + e.what();
    }
    list();
}

void Library::list() {
    entries_.clear();
    for (const Template &each : catalogue_.templates()) entries_.push_back({each.id, text(each.name), text(each.category), each.aspect, -1, entries_.size()});
    int place = 0;
    for (const Json &each : kept_.at("custom")) entries_.push_back({string_of(each, "id"), text(string_of(each, "name")), text(string_of(each, "category")), 0, place++, 0});
}

// What is kept now: another window of the program may have added to it since this one read it.
Json Library::stored() const {
    try {
        const Json saved = store_.read(kStored);
        if (!saved.is_null()) return checked_library(saved, new_id);
    } catch (const std::exception &) {
    }
    return kept_;
}

void Library::keep(Json next) {
    try {
        store_.write(kStored, next);
    } catch (const std::exception &e) {
        throw ValueError(std::string("Library could not be saved. ") + e.what());
    }
    kept_ = std::move(next);
    list();
}

Outlines Library::paths(const Entry &entry) const {
    return entry.own < 0 ? catalogue_.paths(catalogue_.templates().at(entry.place)) : outlines_of(kept_.at("custom").at(static_cast<size_t>(entry.own)).at("paths"));
}

bool Library::favourite(const std::string &id) const {
    const Json &all = kept_.at("favorites");
    return std::find(all.begin(), all.end(), Json(id)) != all.end();
}

std::vector<size_t> Library::matching(const QString &words, const QString &category, bool favourites) const {
    std::vector<size_t> out;
    const QString wanted = words.toLower();
    for (size_t i = 0; i < entries_.size(); ++i) {
        const Entry &each = entries_[i];
        if ((category.isEmpty() || each.category == category) && (!favourites || favourite(each.id)) && (each.name + " " + each.category).toLower().contains(wanted)) out.push_back(i);
    }
    return out;
}

QStringList Library::categories() const {
    QStringList out;
    for (const Entry &each : entries_) out << each.category;
    out.sort();
    out.removeDuplicates();
    return out;
}

void Library::mark(const std::string &id, bool favourite) {
    Json next = stored(), marked = Json::array();
    for (const Json &each : next.at("favorites"))
        if (each != Json(id)) marked.push_back(each);
    if (favourite) marked.push_back(id);
    next["favorites"] = std::move(marked);
    keep(std::move(next));
}

void Library::rename(const std::string &id, const QString &name) {
    Json next = stored();
    for (Json &each : next["custom"])
        if (each.at("id") == Json(id)) {
            each["name"] = text(name);
            each["name"] = checked_template(each).at("name");
        }
    keep(std::move(next));
}

void Library::remove(const std::string &id) {
    Json next = stored(), custom = Json::array(), marked = Json::array();
    for (const Json &each : next.at("custom"))
        if (each.at("id") != Json(id)) custom.push_back(each);
    for (const Json &each : next.at("favorites"))
        if (each != Json(id)) marked.push_back(each);
    next["custom"] = std::move(custom);
    next["favorites"] = std::move(marked);
    keep(std::move(next));
}

void Library::save(const QString &name, const QString &category, const Json &paths) {
    Json next = stored();
    if (next.at("custom").size() >= 200) throw ValueError("Library limit is 200 custom templates; export and remove unused entries");
    Json made = Json::object();
    made["name"] = text(name);
    made["category"] = text(category);
    made["paths"] = paths;
    made = checked_template(made);
    made["id"] = new_id();
    next["custom"].push_back(std::move(made));
    keep(std::move(next));
}

size_t Library::import(const std::string &file) {
    size_t added = 0;
    keep(imported_library(file, stored(), catalogue_.templates(), new_id, added));
    return added;
}

// ---- its window -----------------------------------------------------------------------------------------------

LibraryDialog::LibraryDialog(Editor &editor, Library &library) : QDialog(editor.window()), editor_(editor), library_(library) {
    setObjectName("libraryDialog");
    setWindowTitle("Template library");
    open_at(this, 900, 720);
    auto *column = new QVBoxLayout(this);
    column->addWidget(count_ = new QLabel);
    count_->setObjectName("libraryCount");
    auto *row = new QHBoxLayout;
    column->addLayout(row);
    row->addWidget(search_ = new QLineEdit, 2);
    search_->setObjectName("librarySearch");
    search_->setPlaceholderText("Search flowers, vines, tags…");
    search_->setAccessibleName("Search templates");
    search_->setClearButtonEnabled(true);
    row->addWidget(category_ = choice_field("libraryCategory", {{"", "All categories"}}), 1);
    category_->setAccessibleName("Template category");
    row->addWidget(favourites_ = new QCheckBox("Favourites only"));
    favourites_->setObjectName("libraryFavorites");
    column->addWidget(grid_ = new QListWidget, 1);
    grid_->setObjectName("libraryGrid");
    grid_->setAccessibleName("Templates");
    grid_->setViewMode(QListView::IconMode);
    grid_->setResizeMode(QListView::Adjust);
    grid_->setMovement(QListView::Static);
    grid_->setIconSize({kPicture, kPicture});
    grid_->setGridSize({kPicture + 28, kPicture + 44});
    grid_->setWordWrap(true);
    column->addLayout(row = new QHBoxLayout);
    row->addWidget(previous_ = push("libraryPrevious", "Previous templates", this, [this] {
                       --page_;
                       refresh();
                   }));
    row->addWidget(pages_ = new QLabel);
    pages_->setObjectName("libraryPageInfo");
    row->addWidget(next_ = push("libraryNext", "Next templates", this, [this] {
                       ++page_;
                       refresh();
                   }));
    row->addStretch(1);
    row->addWidget(insert_ = push("libraryInsert", "Insert", this, [this] { insert(); }));
    row->addWidget(favourite_ = push("libraryFavorite", "Favourite", this, [this] {
                       act([this] {
                           const std::string id = library_.entries().at(static_cast<size_t>(chosen())).id;
                           library_.mark(id, !library_.favourite(id));
                       });
                   }));
    row->addWidget(rename_ = push("libraryRename", "Rename…", this, [this] {
                       bool sure = false;
                       const QString name = QInputDialog::getText(this, "Rename", "Template name", QLineEdit::Normal, library_.entries().at(static_cast<size_t>(chosen())).name, &sure);
                       if (sure) rename(name);
                   }));
    row->addWidget(delete_ = push("libraryDelete", "Delete", this, [this] {
                       const Library::Entry entry = library_.entries().at(static_cast<size_t>(chosen()));
                       if (editor_.ask_yes("Delete your template “" + entry.name + "”?")) act([&] { library_.remove(entry.id); });
                   }));
    column->addLayout(row = new QHBoxLayout);
    row->addWidget(push("exportLibrary", "Export library…", this, [this] {
        const QString file = ask_save(editor_, "Export library", "cnc-template-library.json", "Template libraries (*.json)");
        if (!file.isEmpty()) act([&] { write_file(file, library_.exported()); });
    }));
    row->addWidget(push("importLibrary", "Import library…", this, [this] {
        const QString file = ask_open(editor_, "Import library", "Template libraries (*.json)");
        if (file.isEmpty()) return;
        size_t added = 0;
        bool done = false;
        act([&] {
            added = library_.import(read_file(file, 8000000));
            done = true;
        });
        if (done) tell("Imported " + QString::number(added) + " custom templates. Existing entries preserved.");
    }));
    row->addWidget(hint("Inserted at X/Y using Width/Height. Templates contain geometry, not cutting settings."), 1);
    row->addWidget(push("closeLibrary", "Close", this, [this] { hide(); }));
    column->addWidget(message_ = new QLabel);
    message_->setObjectName("libraryMessage");
    message_->setWordWrap(true);

    const auto first = [this] {
        page_ = 0;
        refresh();
    };
    connect(search_, &QLineEdit::textChanged, this, first);
    connect(category_, &QComboBox::activated, this, first);
    connect(favourites_, &QCheckBox::toggled, this, first);
    connect(grid_, &QListWidget::itemActivated, this, [this] { insert(); });
    connect(grid_, &QListWidget::itemSelectionChanged, this, [this] { show_buttons(); });
    if (!library_.problem().empty()) tell(text(library_.problem()), true);
}

int LibraryDialog::chosen() const {
    const QList<QListWidgetItem *> all = grid_->selectedItems();
    return all.isEmpty() ? -1 : all.constFirst()->data(Qt::UserRole).toInt();
}

void LibraryDialog::tell(const QString &words, bool error) {
    message_->setText(words);
    mark_error(message_, error);
}

void LibraryDialog::act(const std::function<void()> &change) {
    try {
        change();
        tell(QString());
    } catch (const std::exception &e) {
        tell(e.what(), true);
    }
    refresh();
}

void LibraryDialog::refresh() {
    const std::string was = chosen() < 0 || static_cast<size_t>(chosen()) >= library_.entries().size() ? std::string() : library_.entries()[static_cast<size_t>(chosen())].id;
    const QString category = category_->currentData().toString();
    const QStringList categories = library_.categories();
    category_->clear();
    category_->addItem("All categories", "");
    for (const QString &each : categories) category_->addItem(each, each);
    category_->setCurrentIndex(std::max(0, category_->findData(category)));
    matching_ = library_.matching(search_->text(), category_->currentData().toString(), favourites_->isChecked());
    const int count = static_cast<int>(matching_.size()), pages = std::max(1, (count + kPage - 1) / kPage);
    page_ = std::max(0, std::min(page_, pages - 1));
    count_->setText(QString("%1 built-in · %2 yours · %3 matching").arg(library_.built_in()).arg(library_.own()).arg(count));
    pages_->setText(count ? QString("Page %1 of %2").arg(page_ + 1).arg(pages) : "No matching templates. Try another search or create one from your design.");
    previous_->setEnabled(page_ > 0);
    next_->setEnabled(page_ + 1 < pages);
    grid_->clear();
    for (int i = page_ * kPage; i < std::min(count, (page_ + 1) * kPage); ++i) {
        const size_t index = matching_[static_cast<size_t>(i)];
        const Library::Entry &entry = library_.entries()[index];
        auto *item = new QListWidgetItem(QIcon(picture(library_.paths(entry), entry.aspect, devicePixelRatioF())), (library_.favourite(entry.id) ? "★ " : "") + entry.name);
        item->setToolTip(entry.name + "\n" + entry.category);
        item->setData(Qt::UserRole, static_cast<int>(index));
        item->setData(Qt::AccessibleTextRole, entry.name + ", " + entry.category);
        item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
        grid_->addItem(item);
        if (entry.id == was) grid_->setCurrentItem(item);
    }
    show_buttons();
}

void LibraryDialog::show_buttons() {
    const int index = chosen();
    const Library::Entry *entry = index < 0 ? nullptr : &library_.entries()[static_cast<size_t>(index)];
    insert_->setEnabled(entry);
    favourite_->setEnabled(entry);
    favourite_->setText(entry && library_.favourite(entry->id) ? "★ Not a favourite" : "☆ Favourite");
    rename_->setEnabled(entry && entry->own >= 0);
    delete_->setEnabled(entry && entry->own >= 0);
}

void LibraryDialog::insert() {
    const int index = chosen();
    if (index < 0) return;
    const Library::Entry entry = library_.entries().at(static_cast<size_t>(index));
    try {
        const Frame place = frame(editor_);
        const Outlines paths = inserted(library_.paths(entry), entry.aspect, place.x, place.y, place.width, place.height);
        check_in_bed(editor_, paths);
        Json object = Json::object();
        object["name"] = text(entry.name);
        object["paths"] = to_json(paths);
        check_room(editor_, {object}, "The drawing would be larger than Studio works with: 3000 outlines and 100000 points.");
        if (!editor_.act([&] { add_objects(editor_, {std::move(object)}); })) return;
        hide();
        editor_.say("Template inserted. Choose cutting or engraving settings and generate a preview.");
    } catch (const std::exception &e) {
        tell(e.what(), true);
    }
}

void LibraryDialog::rename(const QString &name) {
    const Library::Entry entry = library_.entries().at(static_cast<size_t>(chosen()));
    act([&] { library_.rename(entry.id, name); });
}

// ---- a template of one's own ---------------------------------------------------------------------------------

SaveTemplateDialog::SaveTemplateDialog(Editor &editor, Library &library) : QDialog(editor.window()), editor_(editor), library_(library) {
    setObjectName("templateDialog");
    setWindowTitle("Create a reusable template");
    auto *column = new QVBoxLayout(this);
    auto *fields = new Fields;
    column->addWidget(fields);
    fields->add("Name", name_ = new QLineEdit("My template"));
    name_->setObjectName("templateName");
    name_->setMaxLength(80);
    fields->add("Category", category_ = new QLineEdit("My templates"));
    category_->setObjectName("templateCategory");
    category_->setMaxLength(40);
    fields->add("Artwork", source_ = choice_field("templateSource", {{"selected", "Selected object"}, {"all", "Whole design"}}));
    column->addWidget(hint("Saves geometry to this computer's library. Export a backup to move templates between computers."));
    column->addWidget(message_ = new QLabel);
    message_->setObjectName("templateMessage");
    message_->setWordWrap(true);
    message_->setProperty("error", true);
    auto *row = new QHBoxLayout;
    column->addLayout(row);
    row->addStretch(1);
    row->addWidget(push("cancelTemplate", "Cancel", this, [this] { hide(); }));
    row->addWidget(push("confirmTemplate", "Save template", this, [this] { save(); }));
    findChild<QPushButton *>("confirmTemplate")->setDefault(true);
}

void SaveTemplateDialog::open_for_selection() {
    const int index = editor_.selected();
    message_->clear();
    source_->setCurrentIndex(index >= 0 ? 0 : 1);
    name_->setText(index >= 0 ? text(string_of(editor_.document().objects().at(static_cast<size_t>(index)), "name")) : "My design");
    show();
    raise();
    activateWindow();
}

void SaveTemplateDialog::save() {
    try {
        Json paths = Json::array();
        const Json &objects = editor_.document().objects();
        for (size_t i = 0; i < objects.size(); ++i)
            if (source_->currentData() == "all" || static_cast<int>(i) == editor_.selected())
                for (const Json &path : objects.at(i).at("paths")) paths.push_back(path);
        library_.save(name_->text(), category_->text(), paths);
        hide();
        editor_.say("Template saved on this computer. Export your library for a portable backup.");
    } catch (const std::exception &e) {
        message_->setText(e.what());
    }
}

// ---- the tab --------------------------------------------------------------------------------------------------

TemplatesPanel::TemplatesPanel(Editor &editor) : editor_(editor) {
    setObjectName("templatesPanel");
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(4, 0, 4, 4);
    column->addWidget(push("openLibrary", "Template library…", this, [this] { open_library(); }));
    column->addWidget(push("saveTemplate", "Save as template…", this, [this] { open_save(); }));
    column->addWidget(hint("Browse the template library, insert artwork, or save your selection as a reusable template."));
}

Library &TemplatesPanel::library() {
    if (!library_) library_ = std::make_unique<Library>(editor_.store());
    return *library_;
}

void TemplatesPanel::open_library() {
    try {
        if (!browser_) browser_ = new LibraryDialog(editor_, library());
        browser_->refresh();
        browser_->show();
        browser_->raise();
        browser_->activateWindow();
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
}

void TemplatesPanel::open_save() {
    try {
        if (!saver_) saver_ = new SaveTemplateDialog(editor_, library());
        saver_->open_for_selection();
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
}

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite
