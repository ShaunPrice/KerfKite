#include "modeller.hpp"

#include <QCryptographicHash>
#include <QFileDialog>
#include <QLocale>
#include <QToolButton>
#include <QUuid>
#include <cmath>

#include "../core/links.hpp"
#include "../core/model.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

void ask(Editor &editor, QObject *owner, const char *path, Json data, const std::function<void(const Json &)> &done, const Done &refused) {
    QPointer<QObject> alive(owner);
    editor.workstation().work([path, data = std::move(data)](const Workstation::Route &route) { return route(path, data); },
                              [alive, done, refused](const Json &answer) {
                                  if (!alive) return;
                                  if (answer.is_object() && answer.contains("error")) refused(text(string_of(answer, "error")));
                                  else done(answer);
                              });
}

std::string digest(const std::string &text) {
    return QCryptographicHash::hash(QByteArray::fromStdString(text), QCryptographicHash::Sha256).toHex().toStdString();
}

Bed bed_of(Editor &editor) { return {editor.document().number("width"), editor.document().number("height")}; }

void show_tab(Editor &editor, const char *name) {
    if (auto *button = editor.window()->findChild<QToolButton *>(QString("tab_") + name)) button->click();
}

Mesh3D mesh_of(const Json &answer, const QColor &color) {
    Mesh3D out;
    out.color = color;
    out.edges = true;
    for (const Json &v : answer.at("vertices")) out.points.emplace_back(v.at(0).get<float>(), v.at(1).get<float>(), v.at(2).get<float>());
    for (const Json &t : answer.at("triangles")) out.triangles.push_back({t.at(0).get<int>(), t.at(1).get<int>(), t.at(2).get<int>()});
    return out;
}

QString size_text(const Json &mesh, int decimals, bool trimmed) {
    QStringList out;
    const Json &b = mesh.at("bounds");
    for (size_t i = 0; i < 3; ++i) {
        const double size = b.at(i + 3).get<double>() - b.at(i).get<double>();
        out << (trimmed ? text(number_text(fixed(size, decimals))) : QString::number(size, 'f', decimals));
    }
    return out.join(QString::fromUtf8(" \xc3\x97 "));
}

QString amount_text(double value) {
    QString out = QLocale(QLocale::English).toString(value, 'f', 2);
    while (out.endsWith('0')) out.chop(1);
    if (out.endsWith('.')) out.chop(1);
    return out;
}

void save_file(Editor &editor, const QString &suggested, const QString &filter, const std::function<void(const QString &)> &write) {
    const QString file = QFileDialog::getSaveFileName(editor.window(), "Save " + suggested, suggested, filter);
    if (!file.isEmpty()) write(file);
}

Modeller &Modeller::of(Editor &editor) {
    auto *found = editor.findChild<Modeller *>(QString(), Qt::FindDirectChildrenOnly);
    return found ? *found : *new Modeller(editor);
}

Modeller::Modeller(Editor &editor) : QObject(&editor), editor_(editor), model_(empty_model()) {
    timer_.setSingleShot(true);
    timer_.setInterval(350);
    connect(&timer_, &QTimer::timeout, this, [this] {
        commit();
        const Document &d = editor_.document();
        if (shown_ || (!lesson_ && any_stale(d.objects(), d.extra("solidRevision")))) rebuild();
    });
    connect(&editor, &Editor::settling, this, [this] { commit(); });
    connect(&editor, &Editor::changed, this, [this] { follow(); });
    connect(&editor, &Editor::document_replaced, this, [this] { load(true); });
}

void Modeller::say(const QString &text, bool error) {
    said_ = text;
    said_error_ = error;
    emit status_changed();
}

// ---- the project ---------------------------------------------------------------------------------------------

void Modeller::store(const std::function<void(Document::Parts &)> &change) {
    storing_ = true;
    editor_.act([&] { editor_.document().edit(change); });
    storing_ = false;
    stored_ = editor_.document().extra("solidCAD");
}

void Modeller::commit() {
    if (!pending_) return;
    pending_ = false;
    if (lesson_) return;
    store([&](Document::Parts &parts) {
        parts.extras["solidCAD"] = model_;
        parts.extras["solidRevision"] = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    });
}

std::string Modeller::link_revision() {
    const std::string held = string_of(editor_.document().extras(), "solidRevision");
    if (!held.empty()) return held;
    const std::string made = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    store([&](Document::Parts &parts) { parts.extras["solidRevision"] = made; });
    return made;
}

// The project's undo and redo, and another part's changes, reach the model too.
void Modeller::follow() {
    if (storing_ || lesson_ || editor_.document().extra("solidCAD") == stored_) return;
    load(false);
}

void Modeller::load(bool fresh) {
    timer_.stop();
    pending_ = failed_ = false;
    field_.clear();
    if (fresh) {
        history_.clear();
        future_.clear();
        lesson_.reset();
        index_ = 0;
        if (view) view->look(View3D::View::Iso);
        emit lesson_changed();
    }
    stored_ = editor_.document().extra("solidCAD");
    try {
        model_ = read_model(&stored_);
    } catch (const std::exception &e) {
        model_ = empty_model();
        failed_ = true;
        say(e.what(), true);
    }
    index_ = std::min(std::max(index_, 0), static_cast<int>(model_.at("features").size()) - 1);
    emit model_changed(true);
    if (!failed_) return invalidate();
    ++revision_;
    ++request_;
    mesh_ = Json();
    emit mesh_changed();
}

// ---- edits --------------------------------------------------------------------------------------------------

void Modeller::edit(const std::function<void(Json &)> &change, const QString &field) {
    if (failed_) return;
    Json next = model_;
    try {
        change(next);
    } catch (const std::exception &e) {
        return say(e.what(), true);
    }
    if (field.isEmpty() || field != field_ || !typed_.isValid() || typed_.elapsed() > 1000) {
        history_.push_back(model_);
        if (history_.size() > 40) history_.erase(history_.begin());
    }
    future_.clear();
    field_ = field;
    typed_.start();
    model_ = std::move(next);
    index_ = std::min(index_, static_cast<int>(model_.at("features").size()) - 1);
    pending_ = true;
    if (field.isEmpty()) commit();
    emit model_changed(field.isEmpty());
    invalidate();
}

void Modeller::choose(int index) {
    index_ = index;
    emit model_changed(true);
}

void Modeller::step(std::vector<Json> &from, std::vector<Json> &to) {
    if (from.empty() || failed_) return;
    to.push_back(std::move(model_));
    model_ = std::move(from.back());
    from.pop_back();
    field_.clear();
    index_ = std::min(index_, static_cast<int>(model_.at("features").size()) - 1);
    pending_ = true;
    commit();
    emit model_changed(true);
    invalidate();
}

void Modeller::invalidate() {
    ++revision_;
    ++request_;
    mesh_ = Json();
    emit mesh_changed();
    timer_.start();
    if (model_.at("features").empty()) say("Choose a feature type and add the first solid.");
    else say(QString::fromUtf8("Rebuild pending\xe2\x80\xa6"));
}

void Modeller::show(bool on) {
    shown_ = on;
    if (on && !failed_ && mesh_.is_null()) invalidate();
}

// ---- rebuilds -----------------------------------------------------------------------------------------------

void Modeller::rebuild() {
    timer_.stop();
    commit();
    if (failed_ || model_.at("features").empty()) return;
    const unsigned long long ticket = ++request_;
    say(QString::fromUtf8("Rebuilding solid\xe2\x80\xa6"));
    Json data = Json::object();
    data["model"] = model_;
    ask(
        editor_, this, "/api/solid-cad", std::move(data),
        [this, ticket](const Json &answer) {
            if (ticket != request_) return;
            mesh_ = answer;
            emit mesh_changed();
            relink(ticket);
        },
        [this, ticket](const QString &trouble) {
            if (ticket != request_) return;
            mesh_ = Json();
            emit mesh_changed();
            say(trouble, true);
        });
}

void Modeller::relink(unsigned long long ticket) {
    const Document &d = editor_.document();
    const std::string revision = string_of(d.extras(), "solidRevision");
    if (lesson_ || !any_stale(d.objects(), Json(revision))) return finish({});
    const Bed bed = bed_of(editor_);
    QPointer<Modeller> alive(this);
    editor_.workstation().work(
        [objects = d.objects(), revision, model = model_, mesh = mesh_, bed](const Workstation::Route &route) {
            return refresh(objects, revision, model, mesh, bed, route, digest);
        },
        [alive, this, ticket](const Json &answer) {
            if (!alive || ticket != request_) return;
            if (answer.contains("error")) return finish({string_of(answer, "error")});
            std::vector<std::string> issues;
            store([&](Document::Parts &parts) { apply(parts.objects, answer, issues); });
            finish(issues);
        });
}

void Modeller::finish(const std::vector<std::string> &issues) {
    QString words = issues.empty() ? "Solid ready." : "Solid rebuilt.";
    for (const std::string &issue : issues) words += " " + text(issue);
    say(words, !issues.empty());
    if (!lesson_) return;
    lesson_->step = solid::lesson_step(lesson_->step, model_, mesh_);
    emit lesson_changed();
}

void Modeller::replace(const Json &proposed, int index) {
    edit([&](Json &model) {
        model = proposed;
        index_ = index;
    });
}

void Modeller::propose(const Json &proposed, int index, const char *meanwhile, const std::function<void()> &applied, const Done &refused) {
    const unsigned long long start = revision_;
    Json data = Json::object();
    data["model"] = proposed;
    ask(
        editor_, this, "/api/solid-cad", std::move(data),
        [=](const Json &) {
            if (start != revision_) return refused(meanwhile);
            replace(proposed, index);
            applied();
        },
        refused);
}

// ---- the lesson ---------------------------------------------------------------------------------------------

void Modeller::begin_lesson() {
    if (lesson_ || failed_) return;
    commit();
    lesson_ = std::make_unique<Lesson>(Lesson{std::move(model_), std::move(history_), std::move(future_), index_, 0});
    model_ = lesson_model();
    history_.clear();
    future_.clear();
    field_.clear();
    index_ = 0;
    emit lesson_changed();
    emit model_changed(true);
    invalidate();
}

void Modeller::end_lesson(bool keep) {
    if (!lesson_) return;
    const std::unique_ptr<Lesson> before = std::move(lesson_);
    emit lesson_changed();
    history_ = before->history;
    future_.clear();
    field_.clear();
    if (keep) {
        history_.push_back(before->model);
        if (history_.size() > 40) history_.erase(history_.begin());
        pending_ = true;
        commit();
    } else {
        pending_ = false;
        future_ = before->future;
        model_ = before->model;
        index_ = before->index;
        if (editor_.document().extra("solidCAD") != stored_) return load(false);  // the project's undo meanwhile
    }
    emit model_changed(true);
    invalidate();
}

// ---- what is made from it -----------------------------------------------------------------------------------

void Modeller::stl(const std::function<void(const std::string &)> &done, const Done &refused) {
    if (mesh_.is_null()) return refused("Rebuild the solid before exporting.");
    const unsigned long long stamp = revision_;
    Json data = Json::object();
    data["model"] = model_;
    ask(
        editor_, this, "/api/solid-cad/stl", std::move(data),
        [=](const Json &answer) {
            if (stamp != revision_ || mesh_.is_null()) return refused("The model changed. Rebuild and try again.");
            done(answer.at("file").get<std::string>());
        },
        refused);
}

void Modeller::give_relief(ReliefSource source) {
    if (!take_relief) return editor_.say("The 3D relief panel is not in this build.", true);
    if (editor_.act([&] { editor_.document().set("mode", "router"); })) take_relief(source);
}

void Modeller::transfer(const Transfer &how) {
    if (mesh_.is_null() || lesson_) return;
    commit();
    const auto refused = [this](const QString &trouble) { say(trouble, true); };
    try {
        const Bed bed = bed_of(editor_);
        check_placement(mesh_, how.x, how.y, bed, 1e-8, "Set a placement that fits the part inside the work area.");
        if (how.process == "relief") {
            Json staged;
            const Json size = sizes(mesh_);
            if (how.link) {
                staged = Json::object();
                staged["revision"] = link_revision();
                staged["size"] = size;
            }
            return stl(
                [=](const std::string &bytes) {
                    give_relief({"solid-part.stl", bytes, how.x, how.y, size.at(0).get<double>(), size.at(1).get<double>(), size.at(2).get<double>(), staged});
                    editor_.say("Part loaded at its model dimensions. Review cutter, stepover and depth, then generate the relief.");
                },
                refused);
        }
        if (how.section && !std::isfinite(how.z)) throw ValueError("Enter a finite section Z coordinate.");
        const unsigned long long stamp = revision_;
        const auto add = [=](const Json &rings, const QString &name, const Json &section) {
            if (stamp != revision_ || mesh_.is_null()) return refused("The model changed. Rebuild and try again.");
            try {
                const Json paths = place(rings, mesh_, {how.x, how.y}, bed);
                const std::string revision = how.link ? link_revision() : std::string();
                size_t made = 0;
                const bool added = editor_.act([&] {
                    editor_.document().edit([&](Document::Parts &parts) {
                        Json object = Json::object();
                        object["designLayerId"] = editor_.document().active_layer();
                        object["name"] = "Solid \xc2\xb7 " + text(name);
                        object["paths"] = paths;
                        if (how.link) object["solidLink"] = link_for(paths, {how.x, how.y}, section, revision, digest);
                        made = parts.objects.size();
                        parts.objects.push_back(std::move(object));
                        parts.settings["mode"] = text(how.process);
                        parts.settings["operation"] = "line";
                    });
                });
                if (!added) return;
                editor_.select({made});
                show_tab(editor_, "properties");
                show_tab(editor_, "cam");
                editor_.say(name + " added at model scale. Review tool settings and generate a preview.");
            } catch (const std::exception &e) {
                refused(e.what());
            }
        };
        if (!how.section) return add(mesh_.at("profiles"), "XY silhouette", Json());
        Json data = Json::object();
        data["model"] = model_;
        data["z"] = number(how.z);
        const Json z = data.at("z");
        ask(editor_, this, "/api/solid-cad/section", std::move(data),
            [=](const Json &answer) { add(answer.at("profiles"), "Section Z " + text(value_text(z)) + " mm", z); }, refused);
    } catch (const std::exception &e) {
        refused(e.what());
    }
}

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite
