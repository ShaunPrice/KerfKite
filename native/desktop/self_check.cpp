#include "self_check.hpp"

#include <QApplication>
#include <QBuffer>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QLibraryInfo>
#include <QPluginLoader>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>
#include <functional>
#include <memory>

#include "artwork/core/templates.hpp"
#include "artwork/ui/camera.hpp"
#include "artwork/ui/fonts.hpp"
#include "child_process.hpp"
#include "kerfkite/errors.hpp"
#include "main_window.hpp"
#include "static_files.hpp"

namespace kerfkite {
namespace desktop {

namespace {

// An optional part that is not installed.
struct None : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// The plugin that draws on this system's desktop, which this check may be running without.
QString window_plugin() {
#if defined(Q_OS_WIN)
    const QString file = "qwindows.dll";
#elif defined(Q_OS_MACOS)
    const QString file = "libqcocoa.dylib";
#else
    const QString file = "libqxcb.so";
#endif
    for (const QString &folder : QCoreApplication::libraryPaths()) {
        QPluginLoader plugin(folder + "/platforms/" + file);
        if (!QFileInfo::exists(plugin.fileName())) continue;
        if (!plugin.load()) throw ValueError(text(plugin.errorString()));
        return QDir::toNativeSeparators(QFileInfo(plugin.fileName()).absoluteFilePath());
    }
    throw ValueError(text(file + " is in none of " + QCoreApplication::libraryPaths().join(", ")));
}

QString pictures() {
    QByteArray jpeg;
    QBuffer buffer(&jpeg);
    QImage picture(16, 16, QImage::Format_RGB32);
    picture.fill(Qt::white);
    if (!buffer.open(QIODevice::WriteOnly) || !picture.save(&buffer, "JPG") || QImage::fromData(jpeg).size() != picture.size())
        throw ValueError("JPEG pictures cannot be read");
    if (QImage(":/kerfkite/icon.png").isNull()) throw ValueError("the program's icon cannot be read");
    return QImageReader::supportedImageFormats().join(", ");
}

QString bundled_data() {
    artwork::Fonts fonts;
    int faces = 0;
    for (const QString &name : fonts.names())
        if (const artwork::Face *face = fonts.face(name)) {  // none for the single-line face
            if (!face->glyph(U'K') || face->outline(face->glyph(U'K')).empty()) throw ValueError(text("the typeface " + name + " has no letters"));
            ++faces;
        }
    if (faces < 3) throw ValueError("typefaces are missing");
    const artwork::Catalogue catalogue(artwork::bundled("templates.bin"));
    if (catalogue.templates().empty() || catalogue.paths(catalogue.templates().front()).empty()) throw ValueError("the template library is empty");
    const auto guides = QDir(":/kerfkite/guides").entryList({"*.md"}).size();
    if (!guides) throw ValueError("the guides are missing");
    return QString("%1 typefaces, %2 templates, %3 guides").arg(faces).arg(catalogue.templates().size()).arg(guides);
}

QString preview(Workstation &workstation, const QString &folder) {
    MainWindow window(workstation, folder);
    Document &document = window.document();
    document.add_rectangle(10, 10, 60, 40);
    const std::string project = document.save();
    document.clear();
    document.load(project);
    Json answer;
    QEventLoop loop;
    QTimer::singleShot(60000, &loop, &QEventLoop::quit);
    workstation.ask("POST", "/api/generate", window.editor().request(), [&](const Json &made) {
        answer = made;
        loop.quit();
    });
    loop.exec();
    document.mark_saved();
    if (!answer.contains("lines")) throw ValueError(answer.contains("error") ? string_of(answer, "error") : "no answer in a minute");
    return QString("%1 lines, %2 mm of cutting").arg(answer.at("lines").size()).arg(number_of(answer, "cut_length"), 0, 'f', 1);
}

QString kept_files() {
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    // Asked of the nearest folder that is there: the check itself leaves nothing behind.
    QFileInfo place(folder);
    while (!place.exists() && !place.isRoot()) place.setFile(place.absolutePath());
    if (!place.isDir() || !place.isWritable()) throw ValueError(text(folder + " cannot be written"));
    return QDir::toNativeSeparators(folder);
}

QString step(const std::string &program) {
    if (program.empty()) throw None("not installed: no STEP import or export");
    server::ChildProcess child(program, {});
    std::string line;
    const bool sent = child.write("{\"version\":true}");
    child.close_input();
    if (!sent || !child.readline(line, 30)) {
        child.kill();
        throw ValueError("kerfkite-step gave no answer: a library of Open CASCADE may be missing");
    }
    return "Open CASCADE " + text(string_of(Json::parse(line), "open_cascade")) + ", " + QDir::toNativeSeparators(text(program));
}

// It opens no camera, and lists those there are.
QString camera() {
    const std::unique_ptr<artwork::CameraFeed> feed(artwork::system_camera(nullptr));
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    if (!feed) throw None("not here: Qt Multimedia and the libraries it needs are not installed (libqt6multimedia6 on Ubuntu and Debian)");
#else
    if (!feed) throw None("not in this build");
#endif
    const auto found = feed->cameras().size();
    return found ? QString("%1 found").arg(found) : QString("ready, and none is connected");
}

QString relay(const std::string &program) {
    if (program.empty()) throw ValueError("kerfkite-pendant-tls is not beside this program");
    QProcess child;
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(text(program), {"-help"});
    if (!child.waitForFinished(30000) || !child.readAll().contains("kerfkite-pendant-tls")) throw ValueError(text("it could not be started: " + child.errorString()));
    return QDir::toNativeSeparators(text(program));
}

QString phone_page(const std::string &folder) {
    for (const char *name : {"monitor.html", "monitor.js", "monitor.css"})
        if (server::static_file(folder, name).status != 200) throw ValueError(std::string(name) + " is not in " + folder);
    return QDir::toNativeSeparators(QFileInfo(text(folder)).absoluteFilePath());
}

}  // namespace

int self_check() {
    std::printf("KerfKite Desktop %s, Qt %s, %s\n", KERFKITE_VERSION, qVersion(), QGuiApplication::platformName().toUtf8().constData());
    bool whole = true;
    const auto part = [&](const char *name, const std::function<QString()> &check) {
        QString found;
        const char *result = "ok";
        try {
            found = check();
        } catch (const None &e) {
            result = "none", found = e.what();
        } catch (const std::exception &e) {
            result = "FAILED", found = e.what();
            whole = false;
        }
        std::printf("%-6s  %s: %s\n", result, name, found.toUtf8().constData());
        std::fflush(stdout);
    };
    part("window system", window_plugin);
    part("pictures", pictures);
    part("typefaces, templates and guides", bundled_data);
    QTemporaryDir folder;
    Workstation workstation(false);
    part("window and preview", [&] { return preview(workstation, folder.filePath("editor")); });
    part("your settings and drafts", kept_files);
    part("STEP add-on", [&] { return step(workstation.options().step_program); });
    part("live camera", camera);
    part("TLS relay", [&] { return relay(workstation.options().pendant_tls); });
    part("page for phones", [&] { return phone_page(workstation.options().static_dir); });
    workstation.close();
    std::puts(whole ? "This installation works." : "This installation is damaged. Install KerfKite again.");
    return whole ? 0 : 1;
}

}  // namespace desktop
}  // namespace kerfkite
