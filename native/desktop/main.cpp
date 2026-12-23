// kerfkite-desktop: the native editor. Its window, the machining core and the machine's driver are one program:
// no browser, no server and no port.
#include <QApplication>
#include <QCommandLineParser>
#include <QMessageBox>
#include <cstdio>
#include <string>

#include "form.hpp"
#include "main_window.hpp"
#include "workbench/ui/assistant.hpp"

namespace {

// What nothing else caught does not end the program with the work in it.
class Application : public QApplication {
public:
    using QApplication::QApplication;
    bool notify(QObject *to, QEvent *event) override {
        try {
            return QApplication::notify(to, event);
        } catch (const std::exception &e) {
            for (QWidget *window : topLevelWidgets())
                if (auto *main = qobject_cast<kerfkite::desktop::MainWindow *>(window))
                    main->editor().say("KerfKite could not do that: " + QString(e.what()) + ". Save your project under another name and try again.", true);
            return true;
        }
    }
};

}  // namespace

int main(int argc, char **argv) {
    // An assistant's dialogs are answered for it, which only Qt's own can be.
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]).compare(0, 11, "--assistant") == 0) {
            QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
            QApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);
        }
    Application application(argc, argv);
    QApplication::setApplicationName("KerfKite");
    QApplication::setApplicationVersion(KERFKITE_VERSION);
    QCommandLineParser arguments;
    arguments.setApplicationDescription("KerfKite desktop editor");
    arguments.addHelpOption();
    arguments.addVersionOption();
    arguments.addOption({"enable-hardware", "operator opt-in to physical controller ports; requires machine setup and supervised commissioning"});
    arguments.addOption({"assistant", "a window of its own for an AI assistant, in simulation: Model Context Protocol on standard input and output, files in <folder>", "folder"});
    arguments.addOption({"templates", "the template collection for the assistant's tools", "file"});
    arguments.addPositionalArgument("project", "a KerfKite project, or a drawing to import", "[project]");
    arguments.process(application);
    if (arguments.isSet("assistant")) {
        if (arguments.isSet("enable-hardware")) {
            std::fprintf(stderr, "kerfkite-desktop: an assistant's workshop has no physical controller; leave out --enable-hardware\n");
            return 1;
        }
        return kerfkite::desktop::run_assistant(arguments.value("assistant"), arguments.value("templates"));
    }
    try {
        kerfkite::desktop::Workstation workstation(arguments.isSet("enable-hardware"));
        kerfkite::desktop::MainWindow window(workstation);
        kerfkite::desktop::open_at(&window, 1280, 860);
        window.restore_layout();
        window.show();
        if (!arguments.positionalArguments().isEmpty()) window.editor().open_file(arguments.positionalArguments().constFirst());
        const int result = QApplication::exec();
        workstation.close();
        return result;
    } catch (const std::exception &e) {
        QMessageBox::critical(nullptr, "KerfKite", e.what());
        return 1;
    }
}
