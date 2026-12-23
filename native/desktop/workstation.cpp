#include "workstation.hpp"

#include <QCoreApplication>
#include <QFileInfo>
#include <QPointer>
#include <clocale>
#include <csignal>
#include <utility>

#include "kerfkite/errors.hpp"
#include "child_process.hpp"
#include "phone_monitor.hpp"
#include "static_files.hpp"

namespace kerfkite {
namespace desktop {

namespace {

// As kerfkite-studio finds them (server/main.cpp): the phone pendant's TLS program and its page for a phone's browser.
server::Options found_beside(bool enable_hardware) {
    server::Options out;
    out.enable_hardware = enable_hardware;
    // STEP exchange: the Open CASCADE add-on beside this program, or the one KERFKITE_STEP names.
    QString step = qEnvironmentVariable("KERFKITE_STEP");
#ifdef Q_OS_WIN
    if (step.isEmpty()) step = QCoreApplication::applicationDirPath() + "/kerfkite-step.exe";
#else
    if (step.isEmpty()) step = QCoreApplication::applicationDirPath() + "/kerfkite-step";
#endif
    if (QFileInfo::exists(step)) out.step_program = step.toStdString();
#ifdef _WIN32
    const char *relay = "/kerfkite-pendant-tls.exe";
#else
    const char *relay = "/kerfkite-pendant-tls";
#endif
    const std::string here = server::program_directory("");
    if (server::file_exists(here + relay)) out.pendant_tls = here + relay;
    // A Mac application keeps the page among its resources, as only programs may be beside the program.
    const std::string resources = here + "/../Resources/static";
    out.static_dir = server::file_exists(resources + "/monitor.html") ? resources : server::find_static_dir("", (here + "/").c_str());
    return out;
}

// What a program that hosts the server has to set, where Qt has set otherwise.
void settle_process() {
    // Qt takes the user's language on Unix, and with it a decimal comma: the numbers of G-code and of the
    // controller's answers would be written and read wrongly.
    std::setlocale(LC_NUMERIC, "C");
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);  // a phone that goes away in the middle of an answer must not end the program
#endif
}

// Whether a request is for the machine or its pairing, and not a calculation.
bool of_machine(const std::string &path) {
    if (path == "/api/level/program") return false;
    for (const char *each : {"/api/status", "/api/ports", "/api/machine", "/api/setup", "/api/level", "/api/phone-monitor", "/api/arm", "/api/disarm"})
        if (path.compare(0, std::string(each).size(), each) == 0) return true;
    return false;
}

}  // namespace

Workstation::Workstation(bool enable_hardware, server::MachineOptions machine, QObject *parent)
    : Workstation(found_beside(enable_hardware), std::move(machine), parent) {}

Workstation::Workstation(server::Options options, server::MachineOptions machine, QObject *parent)
    : QObject(parent), hardware_(options.enable_hardware), studio_(options, std::move(machine)) {
    settle_process();
    // In turn, as one browser's requests are: a jog asked for before a zero is sent before it.
    ordinary_.setMaxThreadCount(1);
    urgent_.setMaxThreadCount(1);
    calculations_.setMaxThreadCount(1);
    design_.setMaxThreadCount(2);
}

Workstation::~Workstation() { close(); }

void Workstation::close() {
    ordinary_.clear();
    calculations_.clear();
    design_.clear();
    ++stops_;
    studio_.device().refuse_waiting();  // a job still being worked out is not started now
    const auto stop_job = [this] {
        if (!server::truthy(server::member(studio_.device().status(), "active"))) return;
        Json stop = Json::object();
        stop["action"] = "reset";
        call("POST", "/api/command", stop);
    };
    stop_job();
    studio_.monitor().disable();  // and then nothing a phone asks comes after the stop
    stop_job();
    ordinary_.waitForDone();
    urgent_.waitForDone();
    studio_.device().disconnect();  // before a long calculation is waited for
    calculations_.waitForDone();
    design_.waitForDone();
}

Json Workstation::call(const char *method, const std::string &path, const Json &data, const std::string &stops) {
    if (alone_ && path.compare(0, 18, "/api/phone-monitor") == 0) {
        const Json *action = server::member(data, "action");
        Json out = Json::object();
        if (action && *action == Json("status")) out["enabled"] = false;
        else out["error"] = "Use the operator workstation for physical pairing.";
        return out;
    }
    http::Request request;
    request.method = method;
    request.path = request.target = path;
    request.headers.emplace_back("host", "127.0.0.1");
    request.headers.emplace_back("content-type", "application/json");
    request.headers.emplace_back("x-studio-token", studio_.token());
    if (!stops.empty()) request.headers.emplace_back("x-kerfkite-stops", stops);
    if (request.method == "POST") request.body = data.dump();
    Json out;
    try {
        const http::Response response = studio_.handle(request);
        for (const auto &header : response.headers)
            if (header.first == "Content-Type" && (header.second == "model/stl" || header.second == "model/step")) out["file"] = response.body;
        if (out.is_null()) out = Json::parse(response.body, nullptr, false);
    } catch (const std::exception &e) {
        out = Json::object();
        out["error"] = std::string(e.what());
    }
    if (out.is_discarded()) {
        out = Json::object();
        out["error"] = "Studio gave no answer that can be read.";
    }
    return out;
}

void Workstation::ask_on(QThreadPool &pool, const char *method, std::string path, Json data, Answer answer, bool until_stop) {
    QPointer<Workstation> alive(this);
    const unsigned stops = stops_;
    const std::string counted = until_stop ? std::to_string(studio_.device().stops()) : std::string();
    pool.start([this, alive, method, until_stop, stops, counted, path = std::move(path), data = std::move(data), answer = std::move(answer)] {
        Json result;
        if (until_stop && stops != stops_) {
            result = Json::object();
            result["error"] = "Not sent: the machine was stopped first.";
        } else {
            result = call(method, path, data, counted);  // the pools are waited for before this object goes
        }
        QMetaObject::invokeMethod(
            this,
            [alive, answer, result] {
                if (alive && answer) answer(result);
            },
            Qt::QueuedConnection);
    });
}

void Workstation::ask(const char *method, const std::string &path, Json data, Answer answer) {
    ask_on(of_machine(path) ? ordinary_ : calculations_, method, path, std::move(data), std::move(answer), false);
}

void Workstation::command(const std::string &path, Json data, Answer answer) {
    const Json *action = server::member(data, "action");
    ask_on(action && *action == Json("hold") ? urgent_ : ordinary_, "POST", path, std::move(data), std::move(answer), true);
}

void Workstation::work(std::function<Json(const Route &)> job, Answer answer) {
    QPointer<Workstation> alive(this);
    design_.start([this, alive, job = std::move(job), answer = std::move(answer)] {
        Json result;
        try {
            result = job([this](const char *path, const Json &data) {
                Json out = call(data.is_null() ? "GET" : "POST", path, data);
                if (out.is_object() && out.contains("error")) throw ValueError(out.at("error").is_string() ? out.at("error").get<std::string>() : "Request failed");
                return out;
            });
        } catch (const std::exception &e) {
            result = Json::object();
            result["error"] = std::string(e.what());
        }
        QMetaObject::invokeMethod(
            this,
            [alive, answer, result] {
                if (alive && answer) answer(result);
            },
            Qt::QueuedConnection);
    });
}

void Workstation::stop(Answer answer) {
    ++stops_;
    Json data = Json::object();
    data["action"] = "reset";
    ask_on(urgent_, "POST", "/api/command", std::move(data), std::move(answer), false);
}

}  // namespace desktop
}  // namespace kerfkite
