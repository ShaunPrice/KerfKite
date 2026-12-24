// What the editor keeps on this computer beside the projects: tool library, presets, templates, macros, recovery.
// One JSON file for each name in the user's application data folder, written whole or not at all.
#ifndef KERFKITE_DESKTOP_STORE_HPP
#define KERFKITE_DESKTOP_STORE_HPP

#include <QString>

#include "kerfkite/json.hpp"

class QSaveFile;

namespace kerfkite {
namespace desktop {

bool write_whole(QSaveFile &file, const std::string &bytes);  // false: file.errorString() says why

class Store {
public:
    explicit Store(QString folder = QString());  // empty: the user's application data folder
    // Null when there is none, or when it cannot be read (the file is then kept beside it as <name>.damaged).
    Json read(const QString &name);
    void write(const QString &name, const Json &value);  // throws ValueError when it cannot
    void remove(const QString &name);
    QStringList names(const QString &prefix) const;
    QString folder() const { return folder_; }

private:
    QString file(const QString &name) const;
    QString folder_;
};

}  // namespace desktop
}  // namespace kerfkite

#endif
