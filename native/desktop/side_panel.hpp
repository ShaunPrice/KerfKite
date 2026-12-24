// The tabs beside the drawing: their names down one side, the chosen one's sections in a column that scrolls.
#ifndef KERFKITE_DESKTOP_SIDE_PANEL_HPP
#define KERFKITE_DESKTOP_SIDE_PANEL_HPP

#include <QWidget>
#include <map>
#include <vector>

#include "editor.hpp"

class QButtonGroup;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

namespace kerfkite {
namespace desktop {

class Section : public QWidget {
    Q_OBJECT
public:
    Section(const QString &title, QWidget *content, bool open);
    void open(bool on);
    QString title() const;

private:
    QToolButton *head_;
    QWidget *content_;
};

class SidePanel : public QWidget {
    Q_OBJECT
public:
    explicit SidePanel(bool tabs_right, QWidget *parent = nullptr);
    void add_tab(Tab tab, const QString &name);
    bool has(Tab tab) const { return pages_.count(tab) > 0; }
    void add_section(Tab tab, Section *section);
    void show_tab(Tab tab);
    void show_section(Tab tab, Section *section);  // brings its tab forward, opens it, and scrolls to its title
    QWidget *page(const QToolButton *button) const;  // what the tab of this button holds, or null
    QString shown() const;                           // the name of the button of the tab in front

signals:
    void shown_or_hidden();

protected:
    void showEvent(QShowEvent *) override { emit shown_or_hidden(); }
    void hideEvent(QHideEvent *) override { emit shown_or_hidden(); }

private:
    struct Page {
        QToolButton *button;
        QVBoxLayout *column;
        int index;
    };
    QVBoxLayout *names_;
    QStackedWidget *stack_;
    QButtonGroup *group_;
    std::map<Tab, Page> pages_;
};

}  // namespace desktop
}  // namespace kerfkite

#endif
