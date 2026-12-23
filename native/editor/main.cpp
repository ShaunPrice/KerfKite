// kerfkite-editor: KerfKite Studio's native editor (Qt 6).
//
//   kerfkite-editor [PROJECT.cncstudio.json]     the editor window
//
// For tests and scripts, without a window:
//   kerfkite-editor --saved PROJECT              the file as the editor saves it unchanged
//   kerfkite-editor --derived PROJECT            the file as the editor saves it after a change (the design's own text)
//   kerfkite-editor --machining PROJECT          the machining project the core receives
//   kerfkite-editor --derived-after EDITS PROJECT   the derived text after a JSON list of edits: {"edit": "move",
//                                                "object": i, "dx", "dy"}, "rename" (with "name"), "delete",
//                                                "layer-visible" or "layer-output" (with "layer" and "on")
//   kerfkite-editor --gcode PROJECT              the program, as Export G-code writes it
//   kerfkite-editor --render PROJECT OUT.png [WIDTH HEIGHT]   the window drawn off screen, after Generate
//   kerfkite-editor --version
//
// Exit 0 on success, 1 for a usage or file error, 2 when the project or its program is refused (the message is on
// standard error).
#include <QApplication>
#include <QFileInfo>
#include <QImage>
#include <QMenu>

#include <clocale>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "canvas.hpp"
#include "document.hpp"
#include "machining.hpp"
#include "main_window.hpp"

using namespace kerfkite::editor;

namespace {

bool read_file(const std::string &path, std::string &out) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return true;
}

void write_out(const std::string &text) {
#ifdef _WIN32
    // The bytes as they are: in text mode Windows would write each newline as a carriage return and a newline.
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
}

void apply_edits(Document &document, const std::string &edits) {
    const Value list = Value::parse(edits);
    for (const Value &e : list.as_array()) {
        const std::string kind = e.find("edit")->as_string();
        const auto index = [&] { return static_cast<size_t>(e.find("object")->as_number()); };
        if (kind == "move") document.move_object(index(), e.find("dx")->as_number(), e.find("dy")->as_number());
        else if (kind == "rename") document.rename_object(index(), e.find("name")->as_string());
        else if (kind == "delete") document.delete_object(index());
        else if (kind == "layer-visible") document.set_layer_visible(e.find("layer")->as_string(), e.find("on")->as_bool());
        else if (kind == "layer-output") document.set_layer_output(e.find("layer")->as_string(), e.find("on")->as_bool());
        else throw std::runtime_error("Unknown edit " + kind);
    }
}

int command(const std::string &mode, const std::string &path, const std::string &edits = "") {
    std::string bytes;
    if (!read_file(path, bytes)) {
        std::cerr << "kerfkite-editor: cannot read " << path << "\n";
        return 1;
    }
    try {
        const std::string name = QFileInfo(QString::fromStdString(path)).fileName().toStdString();
        Document document = Document::open(bytes, name);
        if (mode == "--derived-after") {
            apply_edits(document, edits);
            write_out(document.save_text());
        } else if (mode == "--saved") write_out(document.save_text());
        else if (mode == "--derived") write_out(document.derived_text());
        else if (mode == "--machining") write_out(document.machining_project().dump());
        else {
            const Machining result = machine(document.machining_project());
            if (!result.ok) {
                std::cerr << result.error << "\n";
                return 2;
            }
            write_out(result.program_text());
            for (const std::string &w : result.warnings) std::cerr << "note: " << w << "\n";
        }
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        return 2;
    }
}

int usage() {
    std::cerr << "usage: kerfkite-editor [PROJECT] | --saved|--derived|--machining|--gcode PROJECT | "
                 "--render PROJECT OUT.png [WIDTH HEIGHT] | --version\n";
    return 1;
}

}  // namespace

int main(int argc, char **argv) {
    const std::string first = argc > 1 ? argv[1] : "";
    if (first == "--version") {
        std::cout << "kerfkite-editor " << KERFKITE_VERSION << "\n";
        return 0;
    }
    if (first == "--saved" || first == "--derived" || first == "--machining" || first == "--gcode") {
        if (argc != 3) return usage();
        return command(first, argv[2]);
    }
    if (first == "--derived-after") {
        if (argc != 4) return usage();
        return command(first, argv[3], argv[2]);
    }
    const bool render = first == "--render";
    if (render && argc != 4 && argc != 6) return usage();
    if (render && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");

    QApplication app(argc, argv);
    // Qt takes the locale from the environment; the core and the project files use the C library's numbers with a
    // decimal point, whatever the language of the desktop.
    std::setlocale(LC_NUMERIC, "C");
    QApplication::setApplicationName(QStringLiteral("KerfKite Studio"));
    QApplication::setOrganizationName(QStringLiteral("KerfKite"));
    QApplication::setApplicationVersion(QStringLiteral(KERFKITE_VERSION));

    MainWindow window;
    if (render) {
        if (!window.open_file(QString::fromLocal8Bit(argv[2]))) return 2;
        if (argc == 6) window.resize(std::atoi(argv[4]), std::atoi(argv[5]));
        window.show();
        QApplication::processEvents();
        window.canvas()->fit();
        const Machining &result = window.generate_now();
        if (!result.ok) std::cerr << "note: no toolpath: " << result.error << "\n";
        QApplication::processEvents();
        const QImage image = window.grab().toImage();
        if (!image.save(QString::fromLocal8Bit(argv[3]))) {
            std::cerr << "kerfkite-editor: cannot write " << argv[3] << "\n";
            return 1;
        }
        return 0;
    }
    if (argc > 2 || (argc == 2 && first.rfind("--", 0) == 0)) return usage();
    window.show();
    if (argc == 2) window.open_file(QString::fromLocal8Bit(argv[1]));
    return app.exec();
}
