// kerfkite-studio: KerfKite Studio's workstation server. It serves the editor at http://127.0.0.1:8765/ in
// simulator mode; --enable-hardware lets it open controller ports and --monitor pairs the phone pendant.
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include "child_process.hpp"
#include "kerfkite/relief.hpp"
#include "phone_monitor.hpp"
#include "static_files.hpp"
#include "studio.hpp"

namespace {

void usage() {
    std::fprintf(stderr,
                 "usage: kerfkite-studio [--port N] [--enable-hardware] [--monitor] [--monitor-port N] [--monitor-plaintext]\n"
                 "                       [--monitor-cert FILE --monitor-key FILE] [--pendant-tls PROGRAM] [--step PROGRAM]\n"
                 "                       [--static DIR] [--end-with-input]\n"
                 "  --enable-hardware   operator opt-in to physical controller ports; requires machine setup and supervised commissioning\n"
                 "  --monitor           enable paired phone monitor and job controls on the LAN\n"
                 "  --monitor-plaintext serve the phone monitor over HTTP: needed for Pocket 0.4.1 and earlier, which cannot\n"
                 "                      verify a pinned certificate\n"
                 "  --monitor-cert, --monitor-key   an HTTPS certificate and its private key for the phone monitor\n"
                 "  --pendant-tls       the phone pendant's TLS relay (default: kerfkite-pendant-tls beside this program)\n"
                 "  --step              the Open CASCADE STEP add-on (default: kerfkite-step beside this program, when installed)\n"
                 "  --end-with-input    end, the machine first, when standard input closes (the desktop launcher's)\n");
}

}  // namespace

int main(int argc, char **argv) {
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif
    using namespace kerfkite::server;
    Options options;
    std::string static_dir;
    bool end_with_input = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto value = [&]() -> std::string {
            if (i + 1 >= argc) {
                usage();
                std::exit(2);
            }
            return argv[++i];
        };
        const auto port = [&] {
            const std::string text = value();
            int number = 0;
            if (kerfkite::http::parse_port(text, number)) return number;
            std::fprintf(stderr, "kerfkite-studio: %s takes a port from 0 to 65535, not \"%s\"\n", arg.c_str(), text.c_str());
            std::exit(2);
        };
        if (arg == "--port") options.port = port();
        else if (arg == "--enable-hardware") options.enable_hardware = true;
        else if (arg == "--monitor") options.monitor = true;
        else if (arg == "--monitor-port") options.monitor_port = port();
        else if (arg == "--monitor-plaintext") options.monitor_plaintext = true;
        else if (arg == "--static") static_dir = value();
        else if (arg == "--monitor-cert") options.monitor_cert = value();
        else if (arg == "--monitor-key") options.monitor_key = value();
        else if (arg == "--monitor-host") options.monitor_host = value();  // for tests: 127.0.0.1 keeps the pendant off the LAN
        else if (arg == "--pendant-tls") options.pendant_tls = value();
        else if (arg == "--step") options.step_program = value();
        else if (arg == "--end-with-input") end_with_input = true;  // for the launcher (packaging/desktop)
        else if (arg == "--help" || arg == "-h") {
            usage();
            return 0;
        } else {
            usage();
            return 2;
        }
    }
    if (options.monitor_cert.empty() != options.monitor_key.empty()) {
        std::fprintf(stderr, "kerfkite-studio: Provide both --monitor-cert and --monitor-key\n");
        return 2;
    }
    if (options.monitor_plaintext && !options.monitor_cert.empty()) {
        std::fprintf(stderr, "kerfkite-studio: Use either --monitor-plaintext or a monitor certificate\n");
        return 2;
    }
    options.static_dir = find_static_dir(static_dir, argv[0]);
    if (options.pendant_tls.empty()) {
#ifdef _WIN32
        const char *relay = "kerfkite-pendant-tls.exe";
#else
        const char *relay = "kerfkite-pendant-tls";
#endif
        const std::string beside = program_directory(argv[0]) + "/" + relay;
        if (file_exists(beside)) options.pendant_tls = beside;
    }
    if (options.step_program.empty()) {
#ifdef _WIN32
        const char *add_on = "kerfkite-step.exe";
#else
        const char *add_on = "kerfkite-step";
#endif
        const std::string beside = program_directory(argv[0]) + "/" + add_on;
        if (file_exists(beside)) options.step_program = beside;
    }
    try {
        Studio studio(options);
        kerfkite::http::Server server("127.0.0.1", options.port);
        if (options.monitor) {
            const kerfkite::Json pairing = studio.monitor().enable();
            std::printf("Phone pairing: %s://<PI-LAN-IP>:%lld/#%s\n", pairing.at("scheme").get<std::string>().c_str(),
                        pairing.at("port").get<long long>(), pairing.at("fragment").get<std::string>().c_str());
            if (pairing.at("encryption") == kerfkite::Json("none"))
                std::printf("The phone monitor is using HTTP: the pairing token and commands are readable on this network.\n");
            std::printf("Open Control \xe2\x86\x92 Phone pendant to view or revoke pairing.\n");
        }
        // Measure this computer's relief contact once, after start-up, so large jobs go the way it favours.
        std::thread([] {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            try {
                kerfkite::relief_calibrate();
            } catch (...) {
            }
        }).detach();
        std::printf("KerfKite Studio at http://127.0.0.1:%d/\n", server.port());
        // The desktop launcher waits for this line before it opens the editor (packaging/desktop/main.go).
        std::printf("KERFKITE_READY\n");
        std::fflush(stdout);
        serve_until_told(studio, server, end_with_input);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "kerfkite-studio: %s\n", e.what());
        return 1;
    }
    return 0;
}
