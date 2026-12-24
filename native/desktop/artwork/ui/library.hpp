// The Templates tab and the template library's window.
#ifndef KERFKITE_DESKTOP_ARTWORK_LIBRARY_HPP
#define KERFKITE_DESKTOP_ARTWORK_LIBRARY_HPP

#include <QDialog>
#include <memory>

#include "../core/templates.hpp"
#include "parts.hpp"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace kerfkite {
namespace desktop {
namespace artwork {

// The built-in templates and the operator's own, which this computer keeps under the name "template-library".
class Library {
public:
    explicit Library(Store &store);
    struct Entry {
        std::string id;
        QString name, category;
        double aspect;  // 0: none
        int own;        // its place among the operator's, or -1
        size_t place;   // among the built-in ones
    };
    const std::vector<Entry> &entries() const { return entries_; }
    size_t built_in() const { return catalogue_.templates().size(); }
    size_t own() const { return kept_.at("custom").size(); }
    Outlines paths(const Entry &entry) const;
    bool favourite(const std::string &id) const;
    std::vector<size_t> matching(const QString &words, const QString &category, bool favourites) const;  // category empty: all
    QStringList categories() const;

    // Each is kept at once, or throws ValueError and changes nothing.
    void mark(const std::string &id, bool favourite);
    void rename(const std::string &id, const QString &name);
    void remove(const std::string &id);
    void save(const QString &name, const QString &category, const Json &paths);
    std::string exported() const { return exported_library(kept_); }
    size_t import(const std::string &file);
    const std::string &problem() const { return problem_; }  // why the kept library could not be read

private:
    Json stored() const;
    void keep(Json next);
    void list();
    Store &store_;
    Catalogue catalogue_;
    Json kept_;
    std::vector<Entry> entries_;
    std::string problem_;
};

class LibraryDialog : public QDialog {
    Q_OBJECT
public:
    LibraryDialog(Editor &editor, Library &library);
    void refresh();
    int chosen() const;  // among the library's entries, or -1
    void insert();
    void rename(const QString &name);

private:
    void act(const std::function<void()> &change);
    void show_buttons();
    void tell(const QString &words, bool error = false);
    Editor &editor_;
    Library &library_;
    std::vector<size_t> matching_;
    int page_ = 0;
    QLabel *count_, *message_, *pages_;
    QLineEdit *search_;
    QComboBox *category_;
    QCheckBox *favourites_;
    QListWidget *grid_;
    QPushButton *previous_, *next_, *insert_, *favourite_, *rename_, *delete_;
};

class SaveTemplateDialog : public QDialog {
    Q_OBJECT
public:
    SaveTemplateDialog(Editor &editor, Library &library);
    void open_for_selection();
    void save();

private:
    Editor &editor_;
    Library &library_;
    QLineEdit *name_, *category_;
    QComboBox *source_;
    QLabel *message_;
};

class TemplatesPanel : public QWidget {
    Q_OBJECT
public:
    explicit TemplatesPanel(Editor &editor);
    void open_library();
    void open_save();

private:
    Library &library();  // read when it is first asked for
    Editor &editor_;
    std::unique_ptr<Library> library_;
    LibraryDialog *browser_ = nullptr;
    SaveTemplateDialog *saver_ = nullptr;
};

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite

#endif
