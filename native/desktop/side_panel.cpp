#include "side_panel.hpp"

#include <QBoxLayout>
#include <QButtonGroup>
#include <QEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <algorithm>

namespace kerfkite {
namespace desktop {

namespace {

// What a tab's scroll area holds. The area asks it for one least height, whatever its width; words that wrap would be
// squeezed into that. It takes the height its words need at the width it has, and the area no less than its width.
class Sheet : public QWidget {
protected:
    bool event(QEvent *event) override {
        const bool done = QWidget::event(event);
        if (layout() && (event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest || event->type() == QEvent::Show)) {
            const int needed = layout()->hasHeightForWidth() ? layout()->totalHeightForWidth(width()) : layout()->totalMinimumSize().height();
            if (needed != minimumHeight()) setMinimumHeight(needed);
            if (auto *area = parentWidget() ? qobject_cast<QScrollArea *>(parentWidget()->parentWidget()) : nullptr) {
                const int least = std::min(340, layout()->totalMinimumSize().width() + area->verticalScrollBar()->sizeHint().width());
                if (least != area->minimumWidth()) area->setMinimumWidth(least);
            }
        }
        return done;
    }
};

}  // namespace

Section::Section(const QString &title, QWidget *content, bool open) : head_(new QToolButton), content_(content) {
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 6);
    column->setSpacing(2);
    head_->setText(title);
    head_->setCheckable(true);
    head_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    head_->setAutoRaise(true);
    head_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    head_->setStyleSheet("QToolButton{font-weight:bold;text-align:left;padding:4px}");
    column->addWidget(head_);
    column->addWidget(content_);
    connect(head_, &QToolButton::toggled, this, [this](bool on) {
        head_->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
        content_->setVisible(on);
    });
    head_->setArrowType(Qt::RightArrow);
    content_->setVisible(false);
    head_->setChecked(open);
}

void Section::open(bool on) { head_->setChecked(on); }
QString Section::title() const { return head_->text(); }

SidePanel::SidePanel(bool tabs_right, QWidget *parent) : QWidget(parent), names_(new QVBoxLayout), stack_(new QStackedWidget), group_(new QButtonGroup(this)) {
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(4, 4, 4, 4);
    row->setSpacing(4);
    names_->setSpacing(2);
    names_->addStretch(1);
    if (tabs_right) row->addWidget(stack_, 1);
    row->addLayout(names_);
    if (!tabs_right) row->addWidget(stack_, 1);
    group_->setExclusive(true);
}

void SidePanel::add_tab(Tab tab, const QString &name) {
    auto *button = new QToolButton;
    button->setText(name);
    button->setObjectName("tab_" + QString(name).toLower().replace(' ', '_'));
    button->setCheckable(true);
    button->setAutoRaise(true);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    button->setMinimumHeight(28);
    button->setStyleSheet("QToolButton:checked{background:#176a9a;color:white;border-radius:4px}");
    names_->insertWidget(names_->count() - 1, button);
    auto *content = new Sheet;
    auto *column = new QVBoxLayout(content);
    column->setContentsMargins(2, 2, 6, 2);
    column->addStretch(1);
    auto *scroll = new QScrollArea;
    scroll->setAccessibleName(name);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    const int index = stack_->addWidget(scroll);
    group_->addButton(button, index);
    connect(button, &QToolButton::clicked, this, [this, index] {
        show();
        stack_->setCurrentIndex(index);
    });
    pages_[tab] = {button, column, index};
    if (index == 0) button->setChecked(true);
}

void SidePanel::add_section(Tab tab, Section *section) {
    QVBoxLayout *column = pages_.at(tab).column;
    column->insertWidget(column->count() - 1, section);
}

void SidePanel::show_tab(Tab tab) {
    const Page &page = pages_.at(tab);
    page.button->setChecked(true);
    stack_->setCurrentIndex(page.index);
}

void SidePanel::show_section(Tab tab, Section *section) {
    show();
    show_tab(tab);
    section->open(true);
    auto *area = qobject_cast<QScrollArea *>(stack_->widget(pages_.at(tab).index));
    QTimer::singleShot(0, section, [area, section] {  // once it is laid out
        area->widget()->layout()->activate();
        area->verticalScrollBar()->setValue(section->y());
    });
}

QWidget *SidePanel::page(const QToolButton *button) const {
    for (const auto &each : pages_)
        if (each.second.button == button) return qobject_cast<QScrollArea *>(stack_->widget(each.second.index))->widget();
    return nullptr;
}

QString SidePanel::shown() const {
    const auto *button = group_->checkedButton();
    return button ? button->objectName() : QString();
}

}  // namespace desktop
}  // namespace kerfkite
