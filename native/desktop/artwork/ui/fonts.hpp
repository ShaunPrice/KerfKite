// The faces lettering is drawn with, by the names the text settings use: the bundled ones, the single-line face, font
// files ("Custom: name.ttf") and the computer's own ("Installed: name").
#ifndef KERFKITE_DESKTOP_ARTWORK_FONTS_HPP
#define KERFKITE_DESKTOP_ARTWORK_FONTS_HPP

#include <QStringList>
#include <map>
#include <memory>

#include "../core/face.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

class Fonts {
public:
    Fonts();
    const QStringList &names() const { return names_; }  // in the order they are offered
    // Null for the single-line face. Throws ValueError for a name that is not among names().
    const Face *face(const QString &name);
    // Both give the name the face has from now on, and throw ValueError when it cannot be used.
    QString add_file(const QString &file);
    QString add_installed(const QString &family, const QString &style);
    static std::vector<std::pair<QString, QString>> installed();  // family and style of each scalable face

private:
    QString keep(const QString &name, std::shared_ptr<const Face> face);
    QStringList names_;
    std::map<QString, std::shared_ptr<const Face>> faces_;
};

// The bytes of a file compiled in: "Lora.ttf", "Lora-OFL.txt", "templates.bin". Throws ValueError when there is none.
std::string bundled(const QString &name);

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite

#endif
