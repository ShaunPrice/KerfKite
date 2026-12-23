#include "workstation.hpp"

#include <QCoreApplication>
#include <QFileInfo>
#include <QPointer>
#include <utility>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

server::Options options(bool enable_hardware) {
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
    return out;
}

}  // namespace

Workstation::Workstation(bool enable_hardware, server::MachineOptions machine, QObject *parent)
    : QObject(parent), hardware_(enable_hardware), studio_(options(enable_hardware), std::move(machine)) {
    // In turn, as one browser's requests are: a jog asked for before a zero is sent before it.
    ordinary_.setMaxThreadCount(1);
    urgent_.setMaxThreadCount(1);
    design_.setMaxThreadCount(2);
}

Workstation::~Workstation() { close(); }

void Workstation::close() {
    ordinary_.clear();
    design_.clear();
    if (server::truthy(server::member(studio_.device().status(), "active"))) {
        Json stop = Json::object();
        stop["action"] = "reset";
        call("POST", "/api/command", stop);
    }
    ordinary_.waitForDone();
    urgent_.waitForDone();
    design_.waitForDone();
    studio_.device().disconnect();
}

Json Workstation::call(const char *method, const std::string &path, const Json &data) {
    http::Request request;
    request.method = method;
    request.path = request.target = path;
    request.headers.emplace_back("host", "127.0.0.1");
    request.headers.emplace_back("content-type", "application/json");
    request.headers.emplace_back("x-studio-token", studio_.token());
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
    pool.start([this, alive, method, until_stop, stops, path = std::move(path), data = std::move(data), answer = std::move(answer)] {
        Json result;
        if (until_stop && stops != stops_) {
            result = Json::object();
            result["error"] = "Not sent: the machine was stopped first.";
        } else {
            result = call(method, path, data);  // the pools are waited for before this object goes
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
    ask_on(ordinary_, method, path, std::move(data), std::move(answer), false);
}

void Workstation::command(const std::string &path, Json data, Answer answer) {
    ask_on(ordinary_, "POST", path, std::move(data), std::move(answer), true);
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
