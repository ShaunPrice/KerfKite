// Assembly: parts of their own, mated by datum frames, with the overlaps the solver finds. A working copy until it is
// saved to the project.
#include <QBoxLayout>
#include <QDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QLineEdit>
#include <QScrollArea>
#include <map>
#include <set>

#include "../../form.hpp"
#include "../core/assembly.hpp"
#include "modeller.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

namespace {

class AssemblyDialog : public QDialog {
public:
    AssemblyDialog(Editor &editor, Json assembly) : QDialog(editor.window()), editor_(editor), assembly_(std::move(assembly)), view_(new View3D) {
        setObjectName("assembly-editor");
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle("Assembly");
        open_at(this, 1060, 720);
        auto *row = new QHBoxLayout(this);
        auto *left = new QVBoxLayout;
        row->addLayout(left, 1);
        left->addWidget(lesson_ = hint("Check the fitted shaft. Change its parent datum X from 20 to 24 mm and solve again to see interference. Restore X to "
                                       "20 mm to recover clearance."));
        lesson_->setObjectName("assembly-lesson");
        lesson_->hide();
        view_->setObjectName("assembly-view");
        view_->setAccessibleName("Solved assembly. Drag or use the arrow keys to turn.");
        left->addWidget(view_, 1);
        status_ = new QLabel;
        status_->setObjectName("assembly-status");
        status_->setWordWrap(true);
        status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        left->addWidget(status_);

        auto *right = new QVBoxLayout;
        row->addLayout(right);
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setFixedWidth(390);
        right->addWidget(scroll, 1);
        auto *inside = new QWidget;
        auto *column = new QVBoxLayout(inside);
        column->setContentsMargins(4, 0, 4, 0);
        column->addWidget(parts_box());
        column->addWidget(free_ = free_box());
        column->addWidget(mated_ = mate_box());
        column->addWidget(more_box());
        column->addStretch(1);
        scroll->setWidget(inside);
        auto *end = new QHBoxLayout;
        right->addLayout(end);
        end->addWidget(solve_ = push("assembly-solve", "Solve && check", this, [this] { attempt([&] { solve(); }); }));
        end->addWidget(push("assembly-apply", "Save assembly to project", this, [this] { attempt([&] { save(); }); }));
        end->addWidget(push("assembly-close", "Close", this, [this] { close(); }));
        connect(&editor_, &Editor::document_replaced, this, [this] { close(); });

        if (!assembly_.at("parts").empty()) active_ = string_of(assembly_.at("parts").at(0), "id");
        controls();
        say("Insert a solid part or try the bearing tutorial.");
        if (!active_.empty()) attempt([&] { solve(); });
    }

private:
    template <class Field> Field *named(Field *field, const QString &label) {
        field->setAccessibleName(label);
        return field;
    }
    void say(const QString &words) { status_->setText(words); }
    void attempt(const std::function<void()> &change) {
        try {
            change();
        } catch (const std::exception &e) {
            say(e.what());
        }
    }
    // A field of three numbers. Typing in it puts the last solution out of date.
    void vector(QGridLayout *grid, const QString &label, const char *key) {
        const int row = grid->rowCount();
        auto *line = named(new QLineEdit("0, 0, 0"), label);
        line->setObjectName(QString("assembly-") + key);
        grid->addWidget(new QLabel(label), row, 0);
        grid->addWidget(line, row, 1);
        connect(line, &QLineEdit::textEdited, this, [this] { invalidate(); });
        vectors_[key] = line;
    }
    std::string vector(const char *key) const { return text(vectors_.at(key)->text()); }

    QGroupBox *parts_box() {
        auto *made = new QGroupBox("Parts");
        auto *grid = new QGridLayout(made);
        part_ = named(choice_field("assembly-part", {}), "Part");
        name_ = named(new QLineEdit, "Part name");
        name_->setObjectName("assembly-name");
        name_->setMaxLength(80);
        grid->addWidget(push("assembly-example", "Try bearing tutorial", this, [this] { example(); }), 0, 0, 1, 2);
        grid->addWidget(add_ = push("assembly-add", "Insert current solid", this, [this] {
            attempt([&] {
                read();
                active_ = add_part(assembly_, model(editor_));
                controls();
                solve();
            });
        }), 1, 0, 1, 2);
        grid->addWidget(new QLabel("Part"), 2, 0);
        grid->addWidget(part_, 2, 1);
        grid->addWidget(new QLabel("Part name"), 3, 0);
        grid->addWidget(name_, 3, 1);
        grid->addWidget(rename_ = push("assembly-rename", "Rename part", this, [this] {
            attempt([&] {
                read();
                rename_part(assembly_, active_, text(name_->text()));
                active_ = trimmed(text(name_->text()));
                invalidate();
                controls();
            });
        }), 4, 0);
        grid->addWidget(remove_ = push("assembly-remove", "Remove part", this, [this] {
            attempt([&] {
                remove_part(assembly_, active_);
                active_ = assembly_.at("parts").empty() ? std::string() : string_of(assembly_.at("parts").at(0), "id");
                invalidate();
                controls();
                if (active_.empty()) say("Assembly is empty.");
                else solve();
            });
        }), 4, 1);
        grid->addWidget(update_ = push("assembly-update", "Replace selected geometry", this, [this] {
            attempt([&] {
                read();
                replace_geometry(assembly_, active_, model(editor_));
                solve();
            });
        }), 5, 0, 1, 2);
        connect(part_, &QComboBox::activated, this, [this](int i) {
            try {
                read();
                active_ = text(part_->itemText(i));
                controls();
            } catch (const std::exception &e) {
                part_->setCurrentIndex(part_->findText(text(active_)));
                say(e.what());
            }
        });
        connect(name_, &QLineEdit::textEdited, this, [this] { invalidate(); });
        parent_ = named(choice_field("assembly-parent", {}), "Mate to");
        grid->addWidget(new QLabel("Mate to"), 6, 0);
        grid->addWidget(parent_, 6, 1);
        connect(parent_, &QComboBox::activated, this, [this] {
            invalidate();
            arrange();
        });
        return made;
    }
    QGroupBox *free_box() {
        auto *made = new QGroupBox("World placement");
        auto *grid = new QGridLayout(made);
        vector(grid, QString::fromUtf8("Origin XYZ \xc2\xb7 mm"), "origin");
        vector(grid, QString::fromUtf8("Rotation XYZ \xc2\xb7 \xc2\xb0"), "rotation");
        return made;
    }
    QGroupBox *mate_box() {
        auto *made = new QGroupBox("Mate");
        auto *grid = new QGridLayout(made);
        kind_ =
            named(choice_field("assembly-kind",
                               {{"fixed", "Fixed frames"}, {"planar", "Coincident planes"}, {"concentric", "Concentric axes"}, {"point", "Coincident points"}}),
                  "Mate type");
        grid->addWidget(new QLabel("Mate type"), 0, 0);
        grid->addWidget(kind_, 0, 1);
        vector(grid, "Parent origin XYZ", "parent-origin");
        vector(grid, "Parent rotation XYZ", "parent-rotation");
        vector(grid, "Child origin XYZ", "child-origin");
        vector(grid, "Child rotation XYZ", "child-rotation");
        grid->addWidget(freedom_ = hint(QString()), grid->rowCount(), 0, 1, 2);
        freedom_->setObjectName("assembly-freedom");
        vector(grid, "Shift in datum XYZ", "offset");
        vector(grid, "Turn in datum XYZ", "turn");
        connect(kind_, &QComboBox::activated, this, [this] {
            for (const char *key : {"offset", "turn"}) vectors_.at(key)->setText("0, 0, 0");
            invalidate();
            arrange();
        });
        return made;
    }
    QGroupBox *more_box() {
        auto *made = new QGroupBox("Additional mates");
        auto *grid = new QGridLayout(made);
        grid->addWidget(
            hint("Add a mate between existing parts. The solver can slide or turn their driving joints. Independent parts stay at their world placements."), 0,
            0, 1, 2);
        target_ = named(choice_field("assembly-target", {}), "Other part");
        relation_ =
            named(choice_field("assembly-relation",
                               {{"planar", "Coincident planes"}, {"concentric", "Concentric axes"}, {"point", "Coincident points"}, {"fixed", "Fixed frames"}}),
                  "Additional mate");
        grid->addWidget(new QLabel("Other part"), 1, 0);
        grid->addWidget(target_, 1, 1);
        grid->addWidget(new QLabel("Additional mate"), 2, 0);
        grid->addWidget(relation_, 2, 1);
        vector(grid, "Other origin XYZ", "extra-parent");
        vector(grid, "Other rotation XYZ", "extra-parent-turn");
        vector(grid, "Selected origin XYZ", "extra-child");
        vector(grid, "Selected rotation XYZ", "extra-child-turn");
        const int row = grid->rowCount();
        grid->addWidget(relate_ = push("assembly-add-relation", "Add mate", this, [this] {
            attempt([&] {
                read();
                add_relation(assembly_, active_,
                             {text(target_->currentText()), text(relation_->currentData().toString()), vector("extra-parent"), vector("extra-parent-turn"),
                              vector("extra-child"), vector("extra-child-turn")});
                invalidate();
                controls();
                solve();
            });
        }), row, 0, 1, 2);
        held_ = new QVBoxLayout;
        grid->addLayout(held_, row + 1, 0, 1, 2);
        return made;
    }

    void controls() {
        const Json *part = part_of(assembly_, active_), *mate = mate_of(assembly_, active_);
        const auto names = [this](QComboBox *box, bool others) {
            for (const Json &each : assembly_.at("parts"))
                if (!others || string_of(each, "id") != active_) box->addItem(text(string_of(each, "id")), text(string_of(each, "id")));
        };
        part_->clear();
        names(part_, false);
        part_->setCurrentIndex(part_->findData(text(active_)));
        parent_->clear();
        parent_->addItem("Independent placement", "");
        names(parent_, true);
        parent_->setCurrentIndex(mate ? std::max(0, parent_->findData(text(string_of(*mate, "parent")))) : 0);
        kind_->setCurrentIndex(std::max(0, kind_->findData(mate ? text(string_of(*mate, "kind")) : QString("fixed"))));
        name_->setText(text(active_));
        const auto put = [&](const char *key, const Json *from, const char *name) {
            vectors_.at(key)->setText(text(vector_text(from ? member(*from, name) : nullptr)));
        };
        put("origin", part, "origin");
        put("rotation", part, "rotation");
        const Json *parent_frame = mate ? member(*mate, "parentFrame") : nullptr, *child_frame = mate ? member(*mate, "childFrame") : nullptr;
        put("parent-origin", parent_frame, "origin");
        put("parent-rotation", parent_frame, "rotation");
        put("child-origin", child_frame, "origin");
        put("child-rotation", child_frame, "rotation");
        put("offset", mate, "offset");
        put("turn", mate, "rotation");
        for (QWidget *each : std::initializer_list<QWidget *>{solve_, remove_, parent_, part_, name_, rename_}) each->setEnabled(part != nullptr);
        const bool solid = !model(editor_).at("features").empty();
        add_->setEnabled(solid && assembly_.at("parts").size() < kMostParts);
        update_->setEnabled(solid && part);
        const QString target = target_->currentText();
        target_->clear();
        names(target_, true);
        target_->setCurrentIndex(std::max(0, target_->findText(target)));
        relate_->setEnabled(target_->count() > 0);
        while (QLayoutItem *item = held_->takeAt(0)) {
            if (item->widget()) item->widget()->deleteLater();
            delete item;
        }
        if (const Json *more = member(assembly_, "constraints"))
            for (size_t i = 0; i < more->size(); ++i) {
                const Json &one = more->at(i);
                auto *line = new QWidget;
                auto *row = new QHBoxLayout(line);
                row->setContentsMargins(0, 0, 0, 0);
                auto *words = new QLabel(text(string_of(one, "child") + " \xe2\x86\x94 " + string_of(one, "parent") + " \xc2\xb7 " + string_of(one, "kind")));
                words->setObjectName("assembly-relations");
                row->addWidget(words, 1);
                row->addWidget(push("assembly-remove-relation", "Remove mate", this, [this, i] {
                    attempt([&] {
                        read();
                        remove_relation(assembly_, i);
                        invalidate();
                        controls();
                    });
                }));
                held_->addWidget(line);
            }
        arrange();
    }
    void arrange() {
        const bool mated = parent_->currentIndex() > 0;
        free_->setVisible(!active_.empty() && !mated);
        mated_->setVisible(!active_.empty() && mated);
        freedom_->setText(freedom_of(text(kind_->currentData().toString())));
    }
    void read() {
        if (active_.empty()) return;
        set_placement(assembly_, active_,
                      {text(parent_->currentData().toString()), text(kind_->currentData().toString()), vector("origin"), vector("rotation"),
                       vector("parent-origin"), vector("parent-rotation"), vector("child-origin"), vector("child-rotation"), vector("offset"), vector("turn")});
    }

    // ---- solving
    void invalidate() {
        ++epoch_;
        view_->clear();
        say("Solve the assembly to check the current placements.");
    }
    void solve(const std::function<void()> &then = nullptr) {
        read();
        const unsigned long long stamp = ++epoch_;
        say(QString::fromUtf8("Solving mates and checking interference\xe2\x80\xa6"));
        Json data = Json::object();
        data["assembly"] = assembly_;
        data["mesh"] = true;
        ask(
            editor_, this, "/api/assembly/solve", data,
            [this, stamp, then](const Json &answer) {
                if (stamp != epoch_) return;
                show_solved(answer);
                say(text(report_of(answer)));
                if (then) then();
            },
            [this, stamp](const QString &trouble) {
                if (stamp != epoch_) return;
                view_->clear();
                say(trouble);
            });
    }
    void show_solved(const Json &answer) {
        static const char *colors[] = {"#5795af", "#dfab64", "#82b59c", "#a493bf"};
        std::set<std::string> touching;
        for (const Json &pair : answer.at("interferences"))
            for (const Json &part : pair.at("parts")) touching.insert(part.get<std::string>());
        std::vector<Mesh3D> meshes;
        for (const auto &item : answer.at("parts").items())
            meshes.push_back(mesh_of(item.value(), QColor(touching.count(item.key()) ? "#ec7259" : colors[meshes.size() % 4])));
        const View3D::Camera camera = view_->camera();
        view_->show(std::move(meshes), {});
        view_->set_camera(camera);
    }
    void example() {
        const unsigned long long stamp = ++epoch_;
        ask(
            editor_, this, "/api/assembly/example", Json(),
            [this, stamp](const Json &answer) {
                if (stamp != epoch_) return;
                assembly_ = answer;
                active_ = "Shaft";
                controls();
                lesson_->show();
                attempt([&] { solve(); });
            },
            [this](const QString &trouble) { say(trouble); });
    }
    void save() {
        const auto keep = [this] {
            if (!editor_.act([&] { editor_.document().set_extra("assembly", active_.empty() ? Json() : assembly_); })) return;
            editor_.say("Assembly saved to the project.");
            close();
        };
        if (active_.empty()) keep();
        else solve(keep);
    }

    Editor &editor_;
    Json assembly_;
    std::string active_;
    unsigned long long epoch_ = 0;
    View3D *view_;
    std::map<std::string, QLineEdit *> vectors_;
    QLabel *lesson_, *status_, *freedom_ = nullptr;
    QWidget *free_, *mated_;
    QVBoxLayout *held_ = nullptr;
    QLineEdit *name_ = nullptr;
    QComboBox *part_ = nullptr, *parent_ = nullptr, *kind_ = nullptr, *target_ = nullptr, *relation_ = nullptr;
    QPushButton *add_ = nullptr, *update_ = nullptr, *remove_ = nullptr, *rename_ = nullptr, *relate_ = nullptr, *solve_ = nullptr;
};

}  // namespace

void open_assembly(Editor &editor) {
    const Json saved = editor.document().extra("assembly");
    try {
        (new AssemblyDialog(editor, read_assembly(&saved)))->open();
    } catch (const std::exception &e) {
        editor.say(e.what(), true);
    }
}

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite
