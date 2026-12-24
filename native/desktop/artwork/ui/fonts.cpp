#include "fonts.hpp"

#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QPainterPath>
#include <QRawFont>

#include "../../editor.hpp"
#include "../core/text.hpp"
#include "kerfkite/errors.hpp"

static void add_resources() { Q_INIT_RESOURCE(artwork); }  // outside every namespace, as it must be

namespace kerfkite {
namespace desktop {
namespace artwork {

namespace {

constexpr qint64 kMostBytes = 8000000;

// A face with the system's outlines, at one pixel for a unit of the font.
class SystemFace : public Face {
public:
    explicit SystemFace(QRawFont font) : font_(std::move(font)), kerning_(font_.fontTable("GPOS").toStdString(), font_.fontTable("kern").toStdString()) {
        if (!font_.isValid() || !(font_.unitsPerEm() > 0)) throw ValueError("This font file cannot be read.");
        font_.setPixelSize(font_.unitsPerEm());
    }
    double units() const override { return font_.unitsPerEm(); }
    int glyph(char32_t character) const override {
        const auto found = font_.glyphIndexesForString(QString::fromUcs4(&character, 1));
        return found.isEmpty() ? 0 : static_cast<int>(found.constFirst());
    }
    double advance(int glyph) const override {
        const auto found = font_.advancesForGlyphIndexes({static_cast<quint32>(glyph)});
        return found.isEmpty() ? 0 : found.constFirst().x();
    }
    double kerning(int left, int right) const override { return kerning_.between(left, right); }
    Strokes outline(int glyph) const override {
        const QPainterPath path = font_.pathForGlyph(static_cast<quint32>(glyph));
        const auto at = [&](int i) { return Point{path.elementAt(i).x, -path.elementAt(i).y}; };
        Strokes out;
        Point start{};
        const auto close = [&] {
            if (!out.empty() && out.back().kind != Stroke::Move && out.back().to != start) out.push_back({Stroke::Line, start, {}, {}});
        };
        for (int i = 0; i < path.elementCount(); ++i) {
            const auto kind = path.elementAt(i).type;
            if (kind == QPainterPath::MoveToElement) {
                close();
                out.push_back({Stroke::Move, start = at(i), {}, {}});
            } else if (kind == QPainterPath::LineToElement) {
                out.push_back({Stroke::Line, at(i), {}, {}});
            } else if (kind == QPainterPath::CurveToElement && i + 2 < path.elementCount()) {
                out.push_back({Stroke::Cubic, at(i + 2), at(i), at(i + 1)});
                i += 2;
            }
        }
        close();
        return out;
    }

private:
    QRawFont font_;
    Kerning kerning_;
};

}  // namespace

std::string bundled(const QString &name) {
    static const bool ready = [] {
        add_resources();
        return true;
    }();
    Q_UNUSED(ready);
    QFile file(":/artwork/" + name);
    if (!file.open(QIODevice::ReadOnly)) throw ValueError("KerfKite has no file called " + text(name) + ".");
    return file.readAll().toStdString();
}

Fonts::Fonts() : names_{"Lora", "Montserrat", "CormorantGaramond", text(std::string(kSingleLine))} { faces_[names_.last()] = nullptr; }

const Face *Fonts::face(const QString &name) {
    if (!names_.contains(name)) throw ValueError("Choose or reload the original font to edit this text.");
    auto found = faces_.find(name);
    if (found == faces_.end()) found = faces_.emplace(name, truetype(bundled(name + ".ttf"))).first;
    return found->second.get();
}

QString Fonts::keep(const QString &name, std::shared_ptr<const Face> face) {
    faces_[name] = std::move(face);
    if (!names_.contains(name)) names_ << name;
    return name;
}

QString Fonts::add_file(const QString &file) {
    if (QFileInfo(file).size() > kMostBytes) throw ValueError("Font exceeds 8 MB");
    const std::string bytes = read_file(file, kMostBytes);
    std::shared_ptr<const Face> face;
    if (has_outlines(bytes)) face = truetype(bytes);
    else face = std::make_shared<SystemFace>(QRawFont(QByteArray::fromStdString(bytes), 100, QFont::PreferNoHinting));
    return keep("Custom: " + QFileInfo(file).fileName(), std::move(face));
}

QString Fonts::add_installed(const QString &family, const QString &style) {
    QFont font = QFontDatabase::font(family, style, 12);
    font.setHintingPreference(QFont::PreferNoHinting);
    const QRawFont raw = QRawFont::fromFont(font);
    if (!raw.isValid()) throw ValueError("This font cannot be used here. You can import a TTF or OTF file.");
    std::string name;
    try {
        name = postscript_name(raw.fontTable("name").toStdString());
    } catch (const std::exception &) {  // the family and style name it as well
    }
    return keep("Installed: " + (name.empty() ? (family + " " + style).trimmed() : text(name)), std::make_shared<SystemFace>(raw));
}

std::vector<std::pair<QString, QString>> Fonts::installed() {
    std::vector<std::pair<QString, QString>> out;
    for (const QString &family : QFontDatabase::families()) {
        if (QFontDatabase::isPrivateFamily(family)) continue;
        for (const QString &style : QFontDatabase::styles(family))
            if (QFontDatabase::isSmoothlyScalable(family, style)) out.emplace_back(family, style);
    }
    return out;
}

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite
