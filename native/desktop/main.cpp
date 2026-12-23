// kerfkite-desktop: the native editor. Its window, the machining core and the machine's driver are one program:
// no browser, no server and no port.
#include <QApplication>
#include <QCommandLineParser>
#include <QMessageBox>

#include "main_window.hpp"

int main(int argc, char **argv) {
    QApplication application(argc, argv);
    QApplication::setApplicationName("KerfKite");
    QApplication::setApplicationVersion(KERFKITE_VERSION);
    QCommandLineParser arguments;
    arguments.setApplicationDescription("KerfKite desktop editor");
    arguments.addHelpOption();
    arguments.addVersionOption();
    arguments.addOption({"enable-hardware", "operator opt-in to physical controller ports; requires machine setup and supervised commissioning"});
    arguments.addPositionalArgument("project", "a KerfKite project, or a drawing to import", "[project]");
    arguments.process(application);
    try {
        kerfkite::desktop::Workstation workstation(arguments.isSet("enable-hardware"));
        kerfkite::desktop::MainWindow window(workstation);
        window.resize(1280, 860);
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
