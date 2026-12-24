// The Text tab: lettering and its fonts, its reliefs and solids, and production labels.
#ifndef KERFKITE_DESKTOP_ARTWORK_TEXT_PANEL_HPP
#define KERFKITE_DESKTOP_ARTWORK_TEXT_PANEL_HPP

#include <QWidget>
#include <map>

#include "../core/text.hpp"
#include "fonts.hpp"
#include "parts.hpp"

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace kerfkite {
namespace desktop {
namespace artwork {

// The curved baseline with a handle at each control point. X in hundredths of the text's width, Y in millimetres.
class BaselineView : public QWidget {
    Q_OBJECT
public:
    explicit BaselineView(QWidget *parent = nullptr);
    void show_line(const Baseline &line, double width);
    void clear();
    QPointF handle(int which) const;  // on the widget: 1 or 2
    QSize sizeHint() const override { return {200, 150}; }

signals:
    void dragged(int which, double percent, double height);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;

private:
    QPointF to_screen(const Point &p) const;
    Baseline line_{};
    double width_ = 0;  // 0: nothing to show
    QRectF view_;       // Y up; it stands still while a handle is dragged
    int held_ = 0;
};

class TextPanel : public QWidget {
    Q_OBJECT
public:
    explicit TextPanel(Editor &editor);
    Json settings() const;  // as an object's textOptions
    void show_settings(const Json &settings);
    // An object with these words at a place, with the tab's other settings; throws ValueError.
    Json object(const std::string &words, double x, double y);

    void add();
    void load_selected();
    void replace_selected();
    void add_font_file(const QString &file);
    void add_installed_font(const QString &family, const QString &style);
    void export_xyz(const QString &file);
    void export_solid(const QString &file);  // answered later on the message line
    void relief(const char *kind);           // "raised" or "recessed"; answered later

signals:
    void edited();

private:
    QDoubleSpinBox *number(const char *name, double low, double high, double value, int decimals, double step, const char *unit);
    void list_fonts(const QString &chosen);
    void copy_symmetric();
    void refresh();
    const Json &selected_object() const;

    Editor &editor_;
    Fonts fonts_;
    QLineEdit *words_;
    QComboBox *font_, *layout_, *mode_, *faces_;
    std::map<std::string, QDoubleSpinBox *> numbers_;
    QWidget *curve_;
    BaselineView *view_;
    QLabel *curve_hint_;
    QPushButton *browse_;
    bool showing_ = false;
};

class LabelsPanel : public QWidget {
    Q_OBJECT
public:
    LabelsPanel(Editor &editor, TextPanel &text);
    void insert();
    void refresh();

private:
    double number(const char *name) const;
    std::vector<std::string> values() const;

    Editor &editor_;
    TextPanel &text_;
    QComboBox *kind_;
    QLineEdit *pattern_;
    std::map<std::string, QDoubleSpinBox *> numbers_;
    QWidget *symbol_, *bar_;
    Proof *proof_;
    QLabel *summary_;
};

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite

#endif
