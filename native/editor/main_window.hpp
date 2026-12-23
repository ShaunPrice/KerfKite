// The native editor's window: the drawing, panels for layers, objects and properties, and the File, Edit, View and
// Machine menus. Generation runs on a thread of its own so the window stays responsive.
#ifndef KERFKITE_EDITOR_MAIN_WINDOW_HPP
#define KERFKITE_EDITOR_MAIN_WINDOW_HPP

#include <QMainWindow>
#include <QPointer>
#include <QString>

#include <memory>
#include <vector>

#include "document.hpp"
#include "machining.hpp"

class QAction;
class QFormLayout;
class QLabel;
class QListWidget;
class QThread;
class QTreeWidget;
class QTreeWidgetItem;

namespace kerfkite::editor {

class Canvas;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    bool open_file(const QString &path);  // false, with a message shown, when the file cannot be opened
    const Document &document() const { return document_; }
    Canvas *canvas() const { return canvas_; }
    // Generates on the calling thread and waits: for tests and the command line.
    const Machining &generate_now();
    bool preview_current() const;

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void build_menus();
    void build_panels();
    void new_project();
    void open_project();
    bool save();
    bool save_as();
    bool write_to(const QString &path);
    void export_program();
    void generate();
    void rename_selected();
    void move_selected();
    void delete_selected();
    void undo();
    void redo();
    bool confirm_discard();

    // Every edit goes through here: the document before it is kept for Undo.
    template <typename Edit>
    void edit(Edit &&change);
    void refresh();  // panels, drawing and title from the document
    void refresh_properties();
    void select(int index);
    void show_machining(const Machining &result, const std::string &project_text);
    void report(const QString &message);

    Document document_;
    QString path_;
    std::vector<Document> undo_, redo_;
    int selected_ = -1;

    Machining machining_;
    std::string machined_project_;  // the project text the current preview was made from
    QPointer<QThread> worker_;
    int generation_ = 0;

    Canvas *canvas_ = nullptr;
    QTreeWidget *layers_ = nullptr;
    QListWidget *objects_ = nullptr;
    QFormLayout *properties_ = nullptr;
    QLabel *cursor_ = nullptr;
    QLabel *job_ = nullptr;
    QAction *undo_action_ = nullptr, *redo_action_ = nullptr, *preview_action_ = nullptr;
    QAction *rename_action_ = nullptr, *move_action_ = nullptr, *delete_action_ = nullptr;
    bool refreshing_ = false;
};

}  // namespace kerfkite::editor

#endif
