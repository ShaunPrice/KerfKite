#include "store.hpp"

#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

bool write_whole(QSaveFile &file, const std::string &bytes) {
    if (!file.open(QIODevice::WriteOnly | QIODevice::Unbuffered)) return false;
    // A full disk takes a part, and says only at the next write that it is full.
    for (qint64 done = 0, size = static_cast<qint64>(bytes.size()); done < size;) {
        const qint64 taken = file.write(bytes.data() + done, size - done);
        if (taken <= 0) return false;
        done += taken;
    }
    return file.commit();
}

Store::Store(QString folder) : folder_(std::move(folder)) {
    if (folder_.isEmpty()) folder_ = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/editor";
}

QString Store::file(const QString &name) const {
    for (const QChar c : name)
        if (!c.isLetterOrNumber() && c != '-' && c != '_') throw ValueError("This name cannot be stored.");
    if (name.isEmpty() || name.size() > 100) throw ValueError("This name cannot be stored.");
    return folder_ + "/" + name + ".json";
}

Json Store::read(const QString &name) {
    QFile in(file(name));
    if (!in.open(QIODevice::ReadOnly)) return Json();
    Json value = Json::parse(in.readAll().toStdString(), nullptr, false);
    in.close();
    if (value.is_discarded()) {
        QFile::remove(in.fileName() + ".damaged");
        QFile::rename(in.fileName(), in.fileName() + ".damaged");
        return Json();
    }
    return value;
}

void Store::write(const QString &name, const Json &value) {
    if (!QDir().mkpath(folder_)) throw ValueError("The editor's folder cannot be made: " + folder_.toStdString());
    QSaveFile out(file(name));
    if (!write_whole(out, value.dump()))
        throw ValueError("It could not be saved on this computer: " + out.errorString().toStdString());
}

void Store::remove(const QString &name) { QFile::remove(file(name)); }

QStringList Store::names(const QString &prefix) const {
    QStringList out;
    for (const QString &found : QDir(folder_).entryList({prefix + "*.json"}, QDir::Files, QDir::Name)) out << found.chopped(5);
    return out;
}

}  // namespace desktop
}  // namespace kerfkite
