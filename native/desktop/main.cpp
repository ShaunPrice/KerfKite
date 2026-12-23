// kerfkite-desktop: the native editor. Its window, the machining core and the machine's driver are one program:
// no browser, no server and no port.
#include <QApplication>
#include <QCommandLineParser>
#include <QMessageBox>
#include <QSocketNotifier>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <string>
#ifndef _WIN32
#include <unistd.h>
#endif

#include "main_window.hpp"
#include "workbench/ui/assistant.hpp"

namespace {

// The program is ended from outside: by a log-out, a shutdown or Ctrl+C. The machine is stopped first; a controller
// left to itself would finish what it holds, with the spindle or the beam on.
kerfkite::desktop::Workstation *open_station = nullptr;

void stop_when_told(QApplication &application) {
    QObject::connect(&application, &QCoreApplication::aboutToQuit, [] {
        if (open_station) open_station->close();
    });
    // The display went away: Qt then leaves by exit(), with the machine still running.
    std::atexit([] {
        if (open_station) open_station->close();
    });
#ifndef _WIN32
    static int told[2];
    if (::pipe(told) != 0) return;
    auto *notifier = new QSocketNotifier(told[0], QSocketNotifier::Read, &application);
    QObject::connect(notifier, &QSocketNotifier::activated, [] {
        if (open_station) open_station->close();
        QCoreApplication::exit(0);
    });
    for (const int signal : {SIGTERM, SIGINT, SIGHUP})
        std::signal(signal, [](int) {
            const char byte = 1;
            if (::write(told[1], &byte, 1) != 1) std::_Exit(1);
        });
#endif
}

}  // namespace

int main(int argc, char **argv) {
    // An assistant's dialogs are answered for it, which only Qt's own can be.
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]).compare(0, 11, "--assistant") == 0) {
            QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
            QApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);
        }
    QApplication application(argc, argv);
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
        const struct Open {
            explicit Open(kerfkite::desktop::Workstation *station) { open_station = station; }
            ~Open() { open_station = nullptr; }
        } open(&workstation);
        stop_when_told(application);
        kerfkite::desktop::MainWindow window(workstation);
        window.resize(1280, 860);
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
