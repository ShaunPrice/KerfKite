#include "../core/profiles.hpp"

#include <QApplication>
#include <QBoxLayout>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QTableWidget>
#include <QUuid>
#include <algorithm>

#include "../../form.hpp"
#include "../core/words.hpp"
#include "panels.hpp"
#include "protocols.hpp"

namespace kerfkite {
namespace desktop {

namespace {

const char *kFormat = "kerfkite-machine/1";
const QString kLibrary = "machines";

QString millimetres(const Json &value) { return QString::fromStdString(machine::words(machine::rounded(value.get<double>(), 3))); }

Json with_id(const std::string &id, const Json &profile) {
    Json out = profile;
    out["id"] = id;
    return out;
}

std::string new_id() { return "user-" + QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString(); }

// Travel that may be left out: the field's lowest value stands for "not known".
QDoubleSpinBox *travel_field(const char *name, const QString &label, bool may_be_blank) {
    QDoubleSpinBox *box = number_field(name, may_be_blank ? 0 : 1, 2000, may_be_blank ? 0 : 1, 3, 10, "mm");
    if (may_be_blank) box->setSpecialValueText("not known");
    box->setAccessibleName(label);
    return box;
}

Json travel_of(const QDoubleSpinBox *box) { return box->value() == box->minimum() && !box->specialValueText().isEmpty() ? Json() : machine::plain(box->value()); }

}  // namespace

Profiles::Profiles(Editor &editor) : editor_(editor) {
    auto *column = new QVBoxLayout(this);
    column->addWidget(profile_ = choice_field("profile", {}));
    profile_->setAccessibleName("Machine profile");
    column->addWidget(hint_ = hint(QString()));
    hint_->setObjectName("profileHint");
    column->addWidget(hint("Store a measured work area and controller dialect. Applying a profile changes the design setup in this project. It never configures a controller."));
    auto *form = new QFormLayout;
    column->addLayout(form);
    form->addRow("Machine name", name_ = new QLineEdit);
    name_->setObjectName("machine-name");
    name_->setMaxLength(80);
    name_->setAccessibleName("Machine name");
    form->addRow("X travel", width_ = travel_field("machine-width", "X travel", false));
    form->addRow("Y travel", height_ = travel_field("machine-height", "Y travel", false));
    form->addRow("Z travel (optional)", z_ = travel_field("machine-z", "Z travel, optional", true));
    std::vector<std::pair<QString, QString>> dialects;
    for (const server::Protocol &protocol : server::protocols()) dialects.emplace_back(text(protocol.id), text(protocol.name));
    form->addRow("Design dialect", dialect_ = choice_field("machine-dialect", dialects));
    dialect_->setAccessibleName("Design dialect");
    column->addWidget(push("machine-save", "Save as new profile", &editor, [this] { save(false); }));
    column->addWidget(update_ = push("machine-update", "Update selected profile", &editor, [this] { save(true); }));
    column->addWidget(read_ = push("machine-read", "Set up from controller", &editor, [this] { read_machine(); }));
    auto *files = new QHBoxLayout;
    column->addLayout(files);
    const QString filter = "KerfKite machine profile (*.json)";
    files->addWidget(push("machine-export", "Export profile…", &editor, [this, filter] {
        const QString file = QFileDialog::getSaveFileName(this, "Export profile", "machine-profile.json", filter);
        if (!file.isEmpty()) export_profile(file);
    }));
    files->addWidget(push("machine-import", "Import profile…", &editor, [this, filter] {
        const QString file = QFileDialog::getOpenFileName(this, "Import profile", QString(), filter);
        if (!file.isEmpty()) import_profile(file);
    }));
    column->addWidget(forget_ = push("machine-forget", "Remove from library", &editor, [this] { forget(); }));
    column->addWidget(info_ = hint(QString()));
    info_->setObjectName("machine-info");

    try {
        profiles_ = stored();
    } catch (const std::exception &) {
        info_->setText("The machine library on this computer could not be read.");
    }
    editor_.workstation().ask("GET", "/api/profiles", Json(), [this](const Json &answer) {
        if (!answer.is_array()) return;
        for (const Json &each : answer) given_.push_back(each);
        restore();
    });
    connect(profile_, &QComboBox::activated, this, [this] { choose(); });
    connect(&editor, &Editor::changed, this, [this] {
        if (editor_.document().extra("machineProfile") != seen_) restore();
        else if (current().empty()) show_area();
    });
    connect(&editor, &Editor::document_replaced, this, [this] { restore(); });
    connect(&editor, &Editor::status_changed, this, [this] { look(); });
    setup_ = new FirstSetup(*this, editor);
}

std::string Profiles::current() const { return text(profile_->currentData().toString()); }

const Json *Profiles::own(const std::string &id) const {
    for (const Json &each : profiles_)
        if (string_of(each, "id") == id) return &each;
    return project_copy_.is_object() && string_of(project_copy_, "id") == id ? &project_copy_ : nullptr;
}

void Profiles::options() {
    const std::string chosen = current();
    profile_->clear();
    profile_->addItem("This project's own work area", "");
    for (const Json &each : given_) profile_->addItem(text(string_of(each, "name")), text(string_of(each, "id")));
    for (const Json &each : profiles_) profile_->addItem(text(string_of(each, "name")), text(string_of(each, "id")));
    if (project_copy_.is_object()) profile_->addItem(text(string_of(project_copy_, "name") + " · project copy"), text(string_of(project_copy_, "id")));
    profile_->setCurrentIndex(std::max(0, profile_->findData(text(chosen))));
}

// The list and the fields as the project has them.
void Profiles::restore() {
    const Json raw = editor_.document().extra("machineProfile");
    seen_ = raw;
    project_copy_ = Json();
    std::string id;
    if (!raw.is_null()) {
        try {
            const Json profile = machine::profile(raw);
            id = string_of(raw, "id");
            const Json *known = own(id);
            if (!known || machine::profile(*known) != profile) {
                if (!machine::own_id(id) || known) id = "project-copy";
                project_copy_ = with_id(id, profile);
            }
            options();
            profile_->setCurrentIndex(profile_->findData(text(id)));
            fields(profile);
            return hint_->setText("Saved design profile · " + text(string_of(profile, "name")));
        } catch (const std::exception &) {
            info_->setText("The saved machine profile could not be read.");
        }
    }
    options();
    profile_->setCurrentIndex(0);
    fields(Json());
    show_area();
}

void Profiles::show_area() {
    const Document &document = editor_.document();
    hint_->setText("Current project work area · " + millimetres(Json(document.number("width"))) + " × " + millimetres(Json(document.number("height"))) + " mm");
}

void Profiles::fields(const Json &profile) {
    const Document &document = editor_.document();
    name_->setText(text(string_of(profile, "name")));
    width_->setValue(number_of(profile, "width", document.number("width")));
    height_->setValue(number_of(profile, "height", document.number("height")));
    z_->setValue(number_of(profile, "zTravel", 0));
    dialect_->setCurrentIndex(dialect_->findData(text(string_of(profile, "protocol", string_of(document.settings(), "protocol")))));
    const std::string id = current();
    const bool mine = std::any_of(profiles_.begin(), profiles_.end(), [&](const Json &each) { return string_of(each, "id") == id; });
    update_->setEnabled(mine);
    forget_->setEnabled(mine);
}

Json Profiles::read() const {
    Json raw = Json::object();
    raw["name"] = text(name_->text());
    raw["width"] = machine::plain(width_->value());
    raw["height"] = machine::plain(height_->value());
    raw["zTravel"] = travel_of(z_);
    raw["protocol"] = text(dialect_->currentData().toString());
    return machine::profile(raw);
}

// What is kept now: another window of the program may have added to it since this one read it.
std::vector<Json> Profiles::stored() const {
    std::vector<Json> out;
    const Json saved = editor_.store().read(kLibrary);
    if (saved.is_null()) return out;
    if (!saved.is_array() || saved.size() > 64) throw ValueError("The machine library on this computer could not be read.");
    for (const Json &each : saved) {
        if (!machine::own_id(string_of(each, "id"))) throw ValueError("The machine library on this computer could not be read.");
        out.push_back(with_id(string_of(each, "id"), machine::profile(each)));
    }
    return out;
}

std::vector<Json> Profiles::latest() const {
    try {
        return stored();
    } catch (const std::exception &) {
        return profiles_;
    }
}

void Profiles::store(std::vector<Json> profiles) {
    if (profiles.size() > 64) throw ValueError("The library holds up to 64 profiles.");
    editor_.store().write(kLibrary, Json(profiles));
    profiles_ = std::move(profiles);
}

void Profiles::check_bed(const Json &profile) const {
    const Document &document = editor_.document();
    for (size_t i = 0; i < document.objects().size(); ++i) {
        const Box box = document.bounds(i);
        if (box[0] < 0 || box[1] < 0 || box[2] > number_of(profile, "width") || box[3] > number_of(profile, "height"))
            throw ValueError("This work area excludes existing artwork. Move the artwork or start a new project first.");
    }
}

void Profiles::apply(const Json &profile, const Json &settings) {
    editor_.document().edit([&](Document::Parts &parts) {
        if (!profile.is_null()) {
            for (const char *name : {"width", "height", "protocol"}) parts.settings[name] = profile.at(name);
            parts.extras["machineProfile"] = profile;
        }
        for (const auto &item : settings.items()) parts.settings[item.key()] = item.value();
    });
    if (profile.is_null()) return;
    seen_ = profile;
    options();
    profile_->setCurrentIndex(profile_->findData(text(string_of(profile, "id"))));
    fields(profile);
    hint_->setText(text(string_of(profile, "name")) + " · " + millimetres(profile.at("width")) + " × " + millimetres(profile.at("height")) + " mm" +
                   (profile.at("zTravel").is_null() ? QString() : " · Z travel " + millimetres(profile.at("zTravel")) + " mm"));
}

void Profiles::choose() {
    const std::string id = current();
    const Json *chosen = own(id);
    const bool done = editor_.act([&] {
        if (chosen) {
            const Json profile = *chosen;
            check_bed(profile);
            return apply(profile);
        }
        const auto given = std::find_if(given_.begin(), given_.end(), [&](const Json &each) { return string_of(each, "id") == id; });
        editor_.document().edit([&](Document::Parts &parts) {
            parts.extras.erase("machineProfile");
            if (given == given_.end()) return;
            parts.settings["width"] = given->at("width");
            parts.settings["height"] = given->at("height");
        });
        seen_ = Json();
        fields(Json());
        if (given != given_.end())
            hint_->setText(text(string_of(*given, "firmware")) +
                           (editor_.workstation().hardware() ? " · physical ports enabled; commissioning required" : " · simulator only; hardware commissioning pending"));
    });
    if (!done) restore();
}

void Profiles::save(bool update) {
    editor_.act([&] {
        const Json profile = read();
        check_bed(profile);
        const std::string id = update ? current() : new_id();
        std::vector<Json> next = latest();
        const auto at = std::find_if(next.begin(), next.end(), [&](const Json &each) { return string_of(each, "id") == id; });
        if (!update) next.push_back(with_id(id, profile));
        else if (at == next.end()) throw ValueError("Select a local profile to update.");
        else *at = with_id(id, profile);
        store(std::move(next));
        project_copy_ = Json();
        apply(with_id(id, profile));
        info_->setText("Profile saved and applied to this project.");
    });
}

void Profiles::forget() {
    const Json *chosen = own(current());
    if (!chosen || !editor_.ask_yes("Remove this profile from the library on this computer? The project keeps its copy.")) return;
    editor_.act([&] {
        const Json profile = *chosen;
        std::vector<Json> next;
        for (const Json &each : latest())
            if (string_of(each, "id") != string_of(profile, "id")) next.push_back(each);
        store(std::move(next));
        restore();
    });
}

void Profiles::export_profile(const QString &file) {
    try {
        write_file(file, Json{{"format", kFormat}, {"profile", read()}}.dump());
        info_->setText("Profile exported.");
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
}

void Profiles::import_profile(const QString &file) {
    try {
        const Json data = Json::parse(read_file(file, 16384), nullptr, false);
        if (string_of(data, "format") != kFormat || !data.contains("profile")) throw ValueError("Choose a KerfKite machine profile.");
        fields(machine::profile(data.at("profile")));
        update_->setEnabled(false);
        info_->setText("Imported for review. Save as new profile to apply.");
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
}

// ---- what a connected controller says about itself

void Profiles::read_machine() {
    editor_.workstation().ask("GET", "/api/setup", Json(), [this](const Json &setup) {
        editor_.workstation().ask("GET", "/api/machine", Json(), [this, setup](const Json &description) {
            if (!bool_of(description, "available")) return editor_.say(text(string_of(description, "reason")), true);
            described(description, setup.contains("report") ? setup.at("report") : Json(), true);
        });
    });
}

void Profiles::look() {
    const Json &status = editor_.status();
    read_->setEnabled(bool_of(status, "connected") && !bool_of(status, "active"));
    if (!bool_of(status, "connected")) {
        looked_ = false;
        return;
    }
    if (looked_ || looking_ || bool_of(status, "simulated") || !bool_of(status, "ready") || bool_of(status, "commanding")) return;
    looking_ = true;
    editor_.workstation().ask("GET", "/api/setup", Json(), [this](const Json &setup) {
        editor_.workstation().ask("GET", "/api/machine", Json(), [this, setup](const Json &description) {
            looking_ = false;
            looked_ = !bool_of(description, "waiting");
            if (bool_of(description, "available")) described(description, setup.contains("report") ? setup.at("report") : Json(), false);
        });
    });
}

void Profiles::described(const Json &description, const Json &report, bool asked) {
    const std::string identity = string_of(description, "identity");
    const auto known = std::find_if(profiles_.begin(), profiles_.end(), [&](const Json &each) { return !identity.empty() && string_of(each, "source") == identity; });
    if (known != profiles_.end()) {
        editor_.act([&] { take_up(description, *known, true); });
        return;
    }
    if (!asked && declined_.count(identity)) return info_->setText("The connected machine is not set up yet. Choose Set up from controller to see what it reports.");
    setup_->offer(description, report);
}

// The machine as it is kept from now on. A machine this project is already set up for keeps what was changed since.
void Profiles::take_up(const Json &description, const Json &profile, bool use) {
    const Json given = profile;
    const bool known = std::any_of(profiles_.begin(), profiles_.end(), [&](const Json &each) { return string_of(each, "id") == string_of(given, "id"); });
    const machine::Fitted fit = machine::fitted(description.at("environment"), editor_.document().settings());
    const bool here = string_of(editor_.document().extra("machineProfile"), "id") == string_of(given, "id");
    if (use && !here) check_bed(given);
    if (!known) {
        std::vector<Json> next = latest();
        next.push_back(given);
        store(std::move(next));
    }
    std::vector<std::string> done{(known ? "Recognised " : "New machine: ") + string_of(given, "name")};
    if (!given.at("zTravel").is_null()) done[0] += ", Z travel " + text(millimetres(given.at("zTravel"))) + " mm";
    if (use) {
        project_copy_ = Json();
        apply(here ? Json() : given, fit.settings);
        done.insert(done.end(), fit.done.begin(), fit.done.end());
    } else {
        options();
    }
    const QString words = text(machine::report_words(description, done));
    info_->setText(words);
    editor_.say(words);
}

FirstSetup::FirstSetup(Profiles &profiles, Editor &editor) : QDialog(editor.window()), profiles_(profiles), editor_(editor) {
    setObjectName("firstSetup");
    setWindowTitle("Set up this machine");
    setModal(false);  // STOP stays within reach
    open_at(this, 560, 600);
    auto *column = new QVBoxLayout(this);
    column->addWidget(found_ = new QLabel);
    found_->setObjectName("setup-found");
    found_->setWordWrap(true);
    rows_ = new QTableWidget(0, 3);
    rows_->setObjectName("setup-rows");
    rows_->setAccessibleName("What the controller reported");
    rows_->setHorizontalHeaderLabels({"Setting", "What it means", "Value"});
    rows_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    rows_->setSelectionMode(QAbstractItemView::NoSelection);
    rows_->verticalHeader()->hide();
    rows_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    rows_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    rows_->horizontalHeader()->setStretchLastSection(true);
    column->addWidget(rows_, 1);
    column->addWidget(watch_ = hint(QString()));
    watch_->setObjectName("setup-watch");
    auto *form = new QFormLayout;
    column->addLayout(form);
    form->addRow("Machine name", name_ = new QLineEdit);
    name_->setObjectName("setup-name");
    name_->setMaxLength(80);
    name_->setAccessibleName("Machine name");
    form->addRow("X travel", width_ = travel_field("setup-width", "X travel", true));
    form->addRow("Y travel", height_ = travel_field("setup-height", "Y travel", true));
    form->addRow("Z travel", z_ = travel_field("setup-z", "Z travel", true));
    column->addWidget(keep_ = new QCheckBox("Keep it under My machine profiles"));
    keep_->setObjectName("setup-keep");
    column->addWidget(use_ = new QCheckBox("Use it for this project: work area, controller, and speeds within its limits"));
    use_->setObjectName("setup-use");
    column->addWidget(problem_ = new QLabel);
    problem_->setObjectName("setup-problem");
    problem_->setWordWrap(true);
    problem_->setProperty("error", true);
    auto *buttons = new QHBoxLayout;
    column->addLayout(buttons);
    buttons->addStretch(1);
    buttons->addWidget(push("setup-later", "Not now", this, [this] { reject(); }));
    auto *save = push("setup-save", "Save", this, [this] { accept(); });
    buttons->addWidget(save);
    const auto offered = [this, save] { save->setEnabled(keep_->isChecked() || use_->isChecked()); };
    connect(keep_, &QCheckBox::toggled, this, offered);
    connect(use_, &QCheckBox::toggled, this, offered);
    // It is about the machine as it stands there now.
    connect(&editor, &Editor::status_changed, this, [this] {
        if (isVisible() && !bool_of(editor_.status(), "connected")) hide();
    });
}

void FirstSetup::offer(const Json &description, const Json &report) {
    description_ = description;
    const std::string firmware = string_of(description, "firmware");
    found_->setText(text("This machine is new to KerfKite" + (firmware.empty() ? std::string() : ": " + firmware) +
                         ". These are the settings its controller reported. They were only read: nothing was written to it, and nothing moves."));
    const std::vector<machine::Reported> rows = machine::reported(editor_.status(), report);
    rows_->setRowCount(static_cast<int>(rows.size()));
    for (size_t i = 0; i < rows.size(); ++i) {
        const std::string *cells[] = {&rows[i].setting, &rows[i].meaning, &rows[i].value};
        for (int k = 0; k < 3; ++k) {
            auto *item = new QTableWidgetItem(text(*cells[k]));
            item->setToolTip(item->text());
            rows_->setItem(static_cast<int>(i), k, item);
        }
    }
    std::string watch = "Firmware travel is often left at its first values: check it against the machine, and correct it here, before you rely on it.";
    for (const Json &warning : description.at("warnings")) watch += " " + warning.get<std::string>() + ".";
    watch_->setText(text(watch));
    const Json &environment = description.at("environment");
    name_->setText(text(string_of(description, "name", firmware)));
    width_->setValue(number_of(environment, "width"));
    height_->setValue(number_of(environment, "height"));
    z_->setValue(number_of(environment, "z_travel"));
    keep_->setChecked(true);
    use_->setChecked(true);
    problem_->clear();
    problem_->hide();
    show();
    rows_->resizeRowsToContents();
    raise();
}

void FirstSetup::accept() {
    try {
        Json raw = Json::object();
        raw["name"] = text(name_->text());
        raw["width"] = travel_of(width_);
        raw["height"] = travel_of(height_);
        raw["zTravel"] = travel_of(z_);
        raw["protocol"] = string_of(description_.at("environment"), "protocol");
        raw["source"] = string_of(description_, "identity");
        const Json profile = with_id(new_id(), machine::profile(raw));
        if (use_->isChecked()) profiles_.check_bed(profile);
        editor_.act([&] {
            if (keep_->isChecked()) return profiles_.take_up(description_, profile, use_->isChecked());
            const machine::Fitted fit = machine::fitted(description_.at("environment"), editor_.document().settings());
            profiles_.apply(with_id("project-copy", profile), fit.settings);
            profiles_.restore();
            editor_.say("The machine's work area is used for this project.");
        });
        hide();
    } catch (const std::exception &e) {
        problem_->setText(e.what());
        problem_->show();
    }
}

void FirstSetup::reject() {
    profiles_.declined_.insert(string_of(description_, "identity"));
    hide();
}

}  // namespace desktop
}  // namespace kerfkite
