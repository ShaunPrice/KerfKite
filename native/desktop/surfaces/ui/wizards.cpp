#include "../core/wizards.hpp"

#include <QBoxLayout>
#include <QStackedWidget>

#include "panel.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

namespace {

class Wizards : public QWidget {
public:
    explicit Wizards(Editor &editor) : editor_(editor) {
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 0, 0, 0);
        column->addWidget(
            hint("Draws a standard project from its dimensions as ordinary outlines, laid out on the sheet. Check the fit on scrap of the same material before "
                 "cutting the whole project."));
        auto *head = new Fields;
        column->addLayout(head);
        head->add("Project",
                  kind_ = choice_field("wizardKind",
                                       {{"box", "Finger-jointed box"}, {"dividers", "Slot-together dividers"}, {"sign", "Sign blank with hanging holes"}}),
                  true);
        const auto page = [this, column](Fields *&fields) {
            auto *made = new QWidget;
            fields = new Fields;
            fields->setContentsMargins(0, 0, 0, 0);
            made->setLayout(fields);
            column->addWidget(made);
            pages_.push_back(made);
        };
        Fields *box, *dividers, *sign;
        page(box);
        page(dividers);
        page(sign);
        const auto size = [](const char *name, double low, double high, double value, int decimals = 2, double step = 1) {
            return number_field(name, low, high, value, decimals, step, "mm");
        };
        // The boxes' own limits hang together, so what does not fit is said when the project is drawn.
        box->add("Outside width", box_[0] = size("boxWidth", 1, 2000, 120));
        box->add("Outside depth", box_[1] = size("boxDepth", 1, 2000, 80));
        box->add("Outside height", box_[2] = size("boxHeight", 1, 2000, 60));
        box->add("Material thickness", box_[3] = size("boxThickness", .5, 50, 6, 2, .1));
        box->add("Finger width", box_[4] = size("boxFinger", 1, 500, 18));
        box->add("Fit allowance", box_[5] = size("boxFit", -1, 1, 0, 2, .01));
        lid_ = new QCheckBox("With a lid, jointed like the bottom");
        lid_->setObjectName("boxLid");
        dogbones_ = new QCheckBox("Dog-bone the inside corners for a router");
        dogbones_->setObjectName("boxDogbones");
        dogbones_->setToolTip("Uses the CAM cutter diameter");
        dogbones_->setChecked(true);
        box->addWidget(lid_, box->rowCount(), 0, 1, 2);
        box->addWidget(dogbones_, box->rowCount(), 0, 1, 2);
        dividers->add("Inside width", dividers_[0] = size("dividerWidth", 10, 2000, 200));
        dividers->add("Inside depth", dividers_[1] = size("dividerDepth", 10, 2000, 150));
        dividers->add("Divider height", dividers_[2] = size("dividerHeight", 2, 1000, 40));
        dividers->add("Material thickness", dividers_[3] = size("dividerThickness", .5, 50, 3, 2, .1));
        dividers->add("Compartments across", dividers_[4] = number_field("dividerColumns", 1, 40, 3, 0));
        dividers->add("Compartments deep", dividers_[5] = number_field("dividerRows", 1, 40, 2, 0));
        dividers->add("Fit allowance", dividers_[6] = size("dividerFit", -1, 1, 0, 2, .01), true);
        sign->add("Width", sign_[0] = size("signWidth", 10, 2000, 200));
        sign->add("Height", sign_[1] = size("signHeight", 10, 2000, 100));
        sign->add("Corner radius", sign_[2] = size("signRadius", 0, 1000, 10));
        sign->add("Hanging hole diameter", sign_[3] = size("signHole", 0, 50, 5, 2, .5));
        sign->add("Hole inset", sign_[4] = size("signInset", 1, 1000, 12), true);
        auto *foot = new Fields;
        column->addLayout(foot);
        foot->add("Gap between parts", gap_ = size("wizardGap", 0, 100, 6, 2, .5), true);
        column->addWidget(push("wizardAdd", "Add project to the design", &editor, [this] { add(); }));
        column->addWidget(status_ = status_line("wizardStatus"));
        connect(kind_, &QComboBox::currentIndexChanged, this, [this] { show_kind(); });
        show_kind();
    }

private:
    void show_kind() {
        for (size_t i = 0; i < pages_.size(); ++i) pages_[i]->setVisible(static_cast<int>(i) == kind_->currentIndex());
    }
    void add() {
        WizardRequest ask;
        ask.kind = text(kind_->currentData().toString());
        ask.box = {box_[0]->value(), box_[1]->value(), box_[2]->value(), box_[3]->value(), box_[4]->value(), box_[5]->value(), lid_->isChecked()};
        ask.dogbones = dogbones_->isChecked();
        ask.dividers = {dividers_[0]->value(), dividers_[1]->value(), dividers_[2]->value(), dividers_[3]->value(),
                        dividers_[4]->value(), dividers_[5]->value(), dividers_[6]->value()};
        ask.sign = {sign_[0]->value(), sign_[1]->value(), sign_[2]->value(), sign_[3]->value(), sign_[4]->value()};
        ask.gap = gap_->value();
        try {
            const Change change = add_project(drawing_of(editor_), ask);
            if (!apply(editor_, change)) return;
            status_->setText(text(change.note));
            status_->show();
        } catch (const std::exception &e) {
            editor_.say(e.what(), true);
        }
    }

    Editor &editor_;
    QComboBox *kind_;
    std::vector<QWidget *> pages_;
    std::array<QDoubleSpinBox *, 6> box_;
    std::array<QDoubleSpinBox *, 7> dividers_;
    std::array<QDoubleSpinBox *, 5> sign_;
    QDoubleSpinBox *gap_;
    QCheckBox *lid_, *dogbones_;
    QLabel *status_;
};

}  // namespace

QWidget *wizards_panel(Editor &editor) { return new Wizards(editor); }

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite
