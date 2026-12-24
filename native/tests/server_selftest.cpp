// Checks of the C++ workstation server (native/server), run by ctest: the workstation's guards, the machine
// routes on the simulator and on a synthetic Grbl controller (a scripted link, never a port), probe levelling,
// the phone pendant's armed start and its confirmation at the workstation, the design routes' own code, the
// key order of a request's parameters, and the HTTP server on the loopback interface.
//
//     kerfkite_server_selftest STATIC_DIR [PENDANT_TLS_RELAY]
//
// STATIC_DIR is studio/static; PENDANT_TLS_RELAY, when given, is kerfkite-pendant-tls, for the pendant's HTTPS.
// Nothing here opens a serial port or listens beyond 127.0.0.1.
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <istream>
#include <memory>
#include <mutex>
#include <ostream>
#include <streambuf>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "child_process.hpp"
#include "design_extra.hpp"
#include "kerfkite/errors.hpp"
#include "http.hpp"
#include "key_order.hpp"
#include "mcp.hpp"
#include "kerfkite/json.hpp"
#include "phone_monitor.hpp"
#include "step_exchange.hpp"
#include "studio.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using kerfkite::Json;
using namespace kerfkite::server;
namespace http = kerfkite::http;

namespace {

int failures = 0, checks = 0;

#define CHECK(condition)                                                                    \
    do {                                                                                    \
        ++checks;                                                                           \
        if (!(condition)) {                                                                 \
            ++failures;                                                                     \
            std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
        }                                                                                   \
    } while (0)

void check_text(const char *file, int line, const std::string &whole, const std::string &part) {
    ++checks;
    if (whole.find(part) == std::string::npos) {
        ++failures;
        std::fprintf(stderr, "%s:%d: \"%s\" does not contain \"%s\"\n", file, line, whole.substr(0, 400).c_str(), part.c_str());
    }
}
#define CHECK_TEXT(text, part) check_text(__FILE__, __LINE__, (text), (part))

std::string static_dir;

http::Request request(const std::string &method, const std::string &path, const std::string &body = std::string(),
                      const std::string &type = "application/json") {
    http::Request r;
    r.method = method;
    r.target = r.path = path;
    r.headers.emplace_back("host", "127.0.0.1:8765");
    if (!type.empty() && !body.empty()) r.headers.emplace_back("content-type", type);
    r.body = body;
    r.peer = "127.0.0.1";
    return r;
}

struct Client {
    Studio &studio;
    http::Response get(const std::string &path) { return studio.handle(request("GET", path)); }
    http::Response raw(const std::string &path, const std::string &body, const std::string &type = "application/json") {
        http::Request r = request("POST", path, body, type);
        r.headers.emplace_back("x-studio-token", studio.token());
        return studio.handle(r);
    }
    http::Response post(const std::string &path, const Json &body) { return raw(path, body.dump()); }
};

Json parsed(const http::Response &response) {
    try {
        return Json::parse(response.body);
    } catch (const std::exception &) {
        return Json();
    }
}

std::string error_of(const http::Response &response) {
    const Json value = parsed(response);
    return value.is_object() && value.contains("error") && value.at("error").is_string() ? value.at("error").get<std::string>() : std::string();
}

std::string text_value(const Json &value) { return value.is_string() ? value.get<std::string>() : std::string(); }

std::string error_of_value(PhoneMonitor &monitor, bool plaintext) {
    try {
        monitor.set_plaintext(Json(plaintext));
    } catch (const std::exception &e) {
        return e.what();
    }
    return std::string();
}

Json sample() {
    return Json::parse(R"({"mode": "router", "width": 100, "height": 100, "feed": 600, "power": 1000, "safe": 5, "depth": 1.2,
                          "step": 0.5, "plunge": 100, "passes": 1, "paths": [[[10, 10], [20, 10], [20, 20]]]})");
}

Json with(Json object, const std::string &key, Json value) {
    object[key] = std::move(value);
    return object;
}

bool wait_until(const std::function<bool()> &done, double seconds = 10) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < deadline) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return done();
}

bool idle(Client &client) {
    return wait_until([&] {
        const Json state = parsed(client.get("/api/status"));
        return state.is_object() && state.at("active") == Json(false);
    });
}

Options options(bool hardware = false) {
    Options o;
    o.static_dir = static_dir;
    o.enable_hardware = hardware;
    o.monitor_port = 0;
    o.monitor_host = "127.0.0.1";
    return o;
}

// ---- a synthetic Grbl controller: a scripted link that answers as a laser-mode Grbl 1.1 does -------------

class SyntheticGrbl : public Link {
public:
    explicit SyntheticGrbl(std::vector<std::string> *written) : written_(written) {}
    void write(const std::string &bytes) override {
        std::lock_guard<std::mutex> hold(m_);
        written_->push_back(bytes);
        if (bytes == "?") {
            replies_.push_back("<Idle|MPos:0.000,0.000,0.000|FS:0,0>");
        } else if (bytes == "\x18") {
            replies_.push_back("Grbl 1.1h ['$' for help]");
        } else if (bytes == "$$\n") {
            for (const char *row : {"$13=0", "$20=0", "$22=1", "$30=1000", "$32=1", "$110=3000", "$111=3000", "$112=500", "$130=420",
                                    "$131=297", "$132=60", "ok"})
                replies_.push_back(row);
        } else if (bytes == "$I\n") {
            replies_.push_back("[VER:1.1h.20190825:]");
            replies_.push_back("[OPT:V,15,128]");
            replies_.push_back("ok");
        } else if (!bytes.empty() && bytes.back() == '\n') {
            replies_.push_back("ok");
        }
    }
    std::string readline(size_t) override {
        {
            std::lock_guard<std::mutex> hold(m_);
            if (!replies_.empty()) {
                std::string line = replies_.front() + "\n";
                replies_.pop_front();
                return line;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        return std::string();
    }
    void close() override {}
    // A line the controller sends of its own accord, such as an alarm.
    void inject(const std::string &line) {
        std::lock_guard<std::mutex> hold(m_);
        replies_.push_back(line);
    }

private:
    std::vector<std::string> *written_;
    std::mutex m_;
    std::deque<std::string> replies_;
};

MachineOptions synthetic(std::vector<std::string> *written, SyntheticGrbl **opened = nullptr) {
    MachineOptions machine;
    machine.open = [written, opened](const std::string &) {
        auto link = std::make_unique<SyntheticGrbl>(written);
        if (opened) *opened = link.get();
        return std::unique_ptr<Link>(std::move(link));
    };
    machine.ports = [] { return std::vector<PortInfo>{{"KK-SYNTHETIC", "Synthetic Grbl controller"}}; };
    // Five times faster than the wall clock: the controller's two-second boot pause takes 0.4 s. Faster, the status
    // polls (every 0.25 s of this clock) come about as often as the transport reads a line (every 10 ms and more on
    // a busy computer), and its replies to the configuration queries are never all read.
    const auto start = std::chrono::steady_clock::now();
    machine.clock = [start] { return 5 * std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); };
    return machine;
}

// ---- the checks ------------------------------------------------------------------------------------------

void guards() {
    Studio studio(options());
    Client client{studio};
    http::Request evil = request("GET", "/api/session");
    evil.headers[0].second = "evil.example";
    CHECK(studio.handle(evil).status == 403);
    http::Request no_token = request("POST", "/api/connect", R"({"port": "simulator"})");
    CHECK(studio.handle(no_token).status == 403);
    CHECK_TEXT(error_of(studio.handle(no_token)), "Reload this page");
    const Json session = parsed(client.get("/api/session"));
    CHECK(session.at("token") == Json(studio.token()));
    CHECK(session.at("hardware_enabled") == Json(false));
    CHECK(client.get("/").status == 200);
    CHECK_TEXT(client.get("/").body, "<html");
    CHECK(client.get("/../server.py").status == 404);
    CHECK(client.get("/no-such-file.js").status == 404);
    CHECK(studio.handle(request("PUT", "/api/status")).status == 405);
}

void malformed_bodies() {
    Studio studio(options());
    Client client{studio};
    for (const char *path : {"/api/connect", "/api/run", "/api/command", "/api/head", "/api/arm", "/api/generate", "/api/disarm",
                             "/api/arm/check", "/api/arm/confirm", "/api/phone-monitor"}) {
        for (const auto &bad : std::vector<std::pair<std::string, std::string>>{
                 {"[]", "application/json"}, {"not json", "application/json"}, {"x", "text/plain"}}) {
            const http::Response response = client.raw(path, bad.first, bad.second);
            CHECK(response.status == 400);
            CHECK(!error_of(response).empty());
        }
    }
    CHECK_TEXT(error_of(client.post("/api/connect", Json::object())), "port");
    CHECK(client.post("/api/connect", Json::parse(R"({"port": 7})")).status == 400);
    client.post("/api/connect", Json::parse(R"({"port": "simulator"})"));
    CHECK_TEXT(error_of(client.post("/api/command", Json::parse(R"({"bogus": 1})"))), "action");
    CHECK_TEXT(error_of(client.post("/api/command", Json::parse(R"({"action": "hold", "bogus": 1})"))), "bogus");
    // Strict JSON routes refuse an undeclared body with 415, as Flask's request.get_json() does.
    CHECK(client.raw("/api/assembly/solve", "x", "text/plain").status == 415);
    CHECK(client.raw("/api/fixture-collision", "{", "application/json").status == 400);
}

void simulator_run() {
    Studio studio(options());
    Client client{studio};
    CHECK(client.post("/api/generate", sample()).status == 200);
    CHECK(client.post("/api/run", Json::parse(R"({"confirmed": true, "project": null})")).status == 400);
    CHECK_TEXT(error_of(client.post("/api/connect", Json::parse(R"({"port": "/dev/ttyUSB0"})"))), "commissioning");
    CHECK(client.post("/api/connect", Json::parse(R"({"port": "simulator"})")).status == 200);
    Json run = Json::object();
    run["confirmed"] = false;
    run["project"] = sample();
    CHECK_TEXT(error_of(client.post("/api/run", run)), "Confirm work zero");
    run["confirmed"] = true;
    const http::Response started = client.post("/api/run", run);
    CHECK(started.status == 200);
    CHECK(parsed(started).at("lines").get<long long>() > 10);
    CHECK(idle(client));
    const Json state = parsed(client.get("/api/status"));
    CHECK(state.at("connected") == Json(true));
    CHECK(state.at("simulated") == Json(true));
    CHECK(state.at("progress") == Json(100));
    CHECK(static_cast<long long>(state.at("log").size()) == parsed(started).at("lines").get<long long>());
    CHECK(client.post("/api/command", Json::parse(R"({"action": "jog", "axis": "X", "distance": 5, "feed": 600})")).status == 200);
    CHECK(idle(client));
    CHECK(client.post("/api/disconnect", Json::object()).status == 200);
    CHECK(parsed(client.get("/api/status")).at("connected") == Json(false));
}

// A stop is answered at once while a job is being worked out, and that job is not started after it.
void stop_comes_first() {
    Studio studio(options());
    Client client{studio};
    CHECK(client.post("/api/connect", Json::parse(R"({"port": "simulator"})")).status == 200);
    Json run = Json::object();
    run["confirmed"] = true;
    run["phone_arm_challenge"] = true;
    Json project = sample();
    project["depth"] = 9.5;
    project["step"] = 0.1;
    Json paths = Json::array();
    for (int y = 0; y < 19; ++y) {
        Json path = Json::array();
        for (int x = 0; x < 100; ++x) path.push_back(Json::array({Json(5 + x * 0.9), Json(5 + y * 4.5 + (x % 2) * 0.5)}));
        paths.push_back(std::move(path));
    }
    project["paths"] = std::move(paths);
    run["project"] = std::move(project);
    const auto lines = [&] { return parsed(client.get("/api/status")).at("log").size(); };
    for (const char *path : {"/api/run", "/api/arm"}) {
        // The stop comes at a different part of the calculation in each turn, by how long this computer took for the last
        // that went through: a first one can take many times as long as the others.
        std::chrono::duration<double> whole{0};
        const auto timed = [&] {
            const auto begun = std::chrono::steady_clock::now();
            http::Response answer = client.post(path, run);
            if (answer.status == 200) whole = std::chrono::steady_clock::now() - begun;
            return answer;
        };
        CHECK(timed().status == 200);
        CHECK(client.post("/api/command", Json::parse(R"({"action": "reset"})")).status == 200 && idle(client));
        int refused = 0;
        for (int turn = 0; turn < 60 && refused < 3; ++turn) {
            const size_t log = lines();
            const auto wait = whole * (turn % 6 + 1) / 8.0;
            http::Response started;
            std::thread asked([&] { started = timed(); });
            std::this_thread::sleep_for(wait);
            CHECK(client.get("/api/status").status == 200 && client.post("/api/command", Json::parse(R"({"action": "reset"})")).status == 200);
            asked.join();
            CHECK(parsed(client.get("/api/status")).at("active") == Json(false));
            if (started.status == 200) continue;  // before the calculation or after it: it was started, and then stopped
            ++refused;
            CHECK_TEXT(error_of(started), "stopped first");
            CHECK(lines() == log);
        }
        CHECK(refused > 0);
        CHECK(idle(client));
    }
    // What a window had in its queue when the stop was pressed is not sent after it, whatever it is.
    const Json jog = Json::parse(R"({"action": "jog", "axis": "X", "distance": 5, "feed": 600})");
    const std::string before = std::to_string(studio.device().stops());
    const auto late = [&](const char *path, const Json &body, const std::string &stops) {
        http::Request r = request("POST", path, body.dump());
        r.headers.emplace_back("x-studio-token", studio.token());
        r.headers.emplace_back("x-kerfkite-stops", stops);
        return studio.handle(r);
    };
    CHECK(late("/api/command", jog, before).status == 200 && idle(client));
    CHECK(client.post("/api/command", Json::parse(R"({"action": "reset"})")).status == 200);
    const std::vector<std::pair<const char *, const char *>> all = {
        {"/api/command", R"({"action": "jog", "axis": "X", "distance": 5, "feed": 600})"}, {"/api/command", R"({"action": "home"})"},
        {"/api/command", R"({"action": "zero"})"}, {"/api/head", R"({"mode": "router", "confirmed": true})"},
        {"/api/setup/probe", R"({"confirmed": true, "axes": "z", "thickness": 12})"}, {"/api/setup/setting", R"({"confirmed": true, "key": "100", "value": 80})"},
        {"/api/setup/macro", R"({"confirmed": true, "lines": ["G0 X1"]})"}};
    const auto log = lines();
    for (const auto &each : all) CHECK_TEXT(error_of(late(each.first, Json::parse(each.second), before)), "stopped first");
    CHECK_TEXT(error_of(late("/api/run", run, before)), "stopped first");
    CHECK_TEXT(error_of(late("/api/arm", run, before)), "stopped first");
    CHECK(lines() == log);
    CHECK(late("/api/command", Json::parse(R"({"action": "reset"})"), before).status == 200);  // a stop always is
    CHECK(error_of(late("/api/command", Json::parse(R"({"action": "hold"})"), before)).find("stopped first") == std::string::npos);  // and so is a hold
    // The web editor sends the count it has from the status: the one of now is taken, and it counts every stop.
    const auto told = [&] { return parsed(client.get("/api/status")).at("stops").get<long long>(); };
    const long long count = told();
    CHECK(client.post("/api/command", Json::parse(R"({"action": "reset"})")).status == 200 && idle(client));
    CHECK(told() == count + 1);
    CHECK_TEXT(error_of(late("/api/command", jog, std::to_string(count))), "stopped first");
    CHECK(late("/api/command", jog, std::to_string(told())).status == 200 && idle(client));
}

void synthetic_controller() {
    std::vector<std::string> written;
    {
        // Physical ports stay closed until the operator enables hardware.
        Studio closed(options(false), synthetic(&written));
        Client client{closed};
        CHECK_TEXT(error_of(client.post("/api/connect", Json::parse(R"({"port": "KK-SYNTHETIC"})"))), "commissioning");
        CHECK(written.empty());
    }
    Studio studio(options(true), synthetic(&written));
    Client client{studio};
    CHECK(parsed(client.get("/api/ports")).at(0).at("device") == Json("KK-SYNTHETIC"));
    CHECK(client.post("/api/connect", Json::parse(R"({"port": "KK-SYNTHETIC"})")).status == 200);
    CHECK(wait_until([&] { return parsed(client.get("/api/status")).at("ready") == Json(true); }));
    const Json machine = parsed(client.get("/api/machine"));
    CHECK(machine.at("travel").at("x") == Json(420));
    CHECK(machine.at("travel").at("y") == Json(297));
    CHECK(machine.at("laser_mode") == Json(true));
    // The controller is in laser mode ($32=1): a router job is refused before anything is sent.
    Json run = Json::object();
    run["confirmed"] = true;
    run["project"] = sample();
    const size_t before = written.size();
    CHECK_TEXT(error_of(client.post("/api/run", run)), "$32 does not match");
    run["project"] = with(sample(), "width", 500);
    run["project"]["mode"] = "laser";
    run["project"]["power"] = 500;
    CHECK_TEXT(error_of(client.post("/api/run", run)), "Work area exceeds");
    for (size_t i = before; i < written.size(); ++i) CHECK(written[i] == "?");  // status polls only
    // Machine readback writes nothing to the controller.
    CHECK(client.post("/api/disconnect", Json::object()).status == 200);
}

void levelling() {
    Studio studio(options());
    Client client{studio};
    Json engraving = sample();
    engraving["depth"] = 0.1;
    engraving["step"] = 0.1;
    engraving["stock_thickness"] = 1.6;
    engraving["paths"] = Json::parse("[[[10, 10], [60, 10], [60, 40], [10, 10]]]");
    Json probe = Json::object();
    probe["project"] = engraving;
    probe["spacing"] = 20;
    CHECK_TEXT(error_of(client.post("/api/level/probe", probe)), "Confirm that the probe");
    probe["confirmed"] = true;
    CHECK_TEXT(error_of(client.post("/api/level/collect", Json::object())), "Probe the stock surface first");
    client.post("/api/connect", Json::parse(R"({"port": "simulator"})"));
    probe["project"] = with(engraving, "mode", "laser");
    CHECK_TEXT(error_of(client.post("/api/level/probe", probe)), "router jobs");
    probe["project"] = engraving;
    CHECK(client.post("/api/level/probe", probe).status == 200);
    CHECK(idle(client));
    const http::Response collected = client.post("/api/level/collect", Json::object());
    CHECK(collected.status == 200);
    const Json level = parsed(collected);
    CHECK(level.at("surface").is_object());
    CHECK(level.at("surface").at("highest").get<double>() > level.at("surface").at("lowest").get<double>());
    Json program = Json::object();
    program["project"] = engraving;
    const Json levelled = parsed(client.post("/api/level/program", program));
    CHECK(levelled.at("lines").size() > 20);
    Json run = Json::object();
    run["confirmed"] = true;
    run["leveled"] = true;
    run["project"] = engraving;
    CHECK(parsed(client.post("/api/run", run)).at("lines") == Json(static_cast<long long>(levelled.at("lines").size())));
    CHECK(idle(client));
    // Setting work zero forgets the surface.
    CHECK(client.post("/api/command", Json::parse(R"({"action": "zero"})")).status == 200);
    CHECK(parsed(client.get("/api/level")).at("surface").is_null());
    CHECK_TEXT(error_of(client.post("/api/run", run)), "Probe the stock surface before");
    // Heights and places measured with other steps per millimetre are not those of the machine any more.
    CHECK(idle(client));
    studio.level_surface = Json::parse(R"({"offsets": [0, 0.1]})");
    CHECK(client.post("/api/setup/setting", Json::parse(R"({"confirmed": true, "key": "100", "value": 81})")).status == 200);
    CHECK(studio.level_surface.is_null());
}

// A relief that its cutter would cut too deep starts nowhere before the operator has said yes to it.
void relief_cutter_asked() {
    Studio studio(options());
    Client client{studio};
    client.post("/api/connect", Json::parse(R"({"port": "simulator"})"));
    Json project = sample();
    project["paths"] = Json::parse("[[[10, 10], [30, 10]]]");
    project["path_depths"] = Json::parse("[[-1, -1.5]]");
    project["relief_cutter"] = Json::parse(R"({"diameter": 3, "shape": "ball"})");
    project["tool_diameter"] = 6;
    const Json made = parsed(client.post("/api/generate", project));
    CHECK(made.at("cuts_too_deep") == Json(true) && made.at("cutter_warnings").size() == 1);
    Json run = Json::object();
    run["project"] = project;
    run["confirmed"] = run["phone_arm_challenge"] = true;
    const auto lines = [&] { return parsed(client.get("/api/status")).at("log").size(); };
    const size_t before = lines();
    Json tile = run;
    tile["tile"] = Json::parse(R"({"width": 50, "height": 50, "column": 0, "row": 0})");
    for (const char *word : {"", "false", "1", "\"yes\"", "null"}) {
        if (*word) run["cutter_confirmed"] = tile["cutter_confirmed"] = Json::parse(word);
        for (const char *path : {"/api/run", "/api/arm"}) CHECK_TEXT(error_of(client.post(path, run)), "cut too deep");
        CHECK_TEXT(error_of(client.post("/api/run", tile)), "cut too deep");
    }
    CHECK(lines() == before && parsed(client.get("/api/status")).at("active") == Json(false));
    run["cutter_confirmed"] = tile["cutter_confirmed"] = true;
    CHECK(client.post("/api/run", run).status == 200 && idle(client));
    CHECK(client.post("/api/run", tile).status == 200 && idle(client));
    Json divide = Json::object();
    divide["project"] = project;
    divide["tile_width"] = divide["tile_height"] = 50;
    CHECK(parsed(client.post("/api/tile", divide)).at("cuts_too_deep") == Json(true));
    // The phone says it beside the armed job, and no longer than that is armed.
    const std::string bearer = "Bearer " + studio.monitor().enable().at("token").get<std::string>();
    const auto phone = [&] {
        http::Request r = request("GET", "/api/status");
        r.headers.emplace_back("authorization", bearer);
        return parsed(studio.monitor().handle(r));
    };
    CHECK(!phone().contains("caution"));
    CHECK(client.post("/api/arm", run).status == 200);
    CHECK(phone().at("caution") == made.at("cutter_warnings").at(0));
    client.post("/api/command", Json::parse(R"({"action": "reset"})"));
    CHECK(phone().at("armed") == Json(false) && !phone().contains("caution") && idle(client));
    // A smaller cutter leaves stock: that is said, and not asked about.
    run.erase("cutter_confirmed");
    run["project"]["tool_diameter"] = 2;
    CHECK(parsed(client.post("/api/generate", run.at("project"))).at("cuts_too_deep") == Json(false));
    CHECK(client.post("/api/arm", run).status == 200 && phone().at("caution").get<std::string>().find("stock standing") != std::string::npos);
    CHECK(client.post("/api/run", run).status == 200 && idle(client));
    // The right one is not mentioned.
    run["project"]["tool_diameter"] = 3;
    CHECK(client.post("/api/arm", run).status == 200 && phone().at("armed") == Json(true) && !phone().contains("caution"));
}

void phone_start() {
    Studio studio(options());
    Client client{studio};
    client.post("/api/connect", Json::parse(R"({"port": "simulator"})"));
    Json arm = Json::object();
    arm["project"] = sample();
    arm["confirmed"] = true;
    CHECK_TEXT(error_of(client.post("/api/arm", arm)), "Reload the updated workstation");
    arm["phone_arm_challenge"] = true;
    const Json armed = parsed(client.post("/api/arm", arm));
    const std::string arm_id = armed.at("arm_id").get<std::string>();
    CHECK(arm_id.size() >= 40);
    Json check = Json::object();
    check["arm_id"] = arm_id;
    CHECK(parsed(client.post("/api/arm/check", check)).at("armed") == Json(true));
    check["arm_id"] = "another tab";
    CHECK(parsed(client.post("/api/arm/check", check)).at("armed") == Json(false));

    // The phone pairs with the listener's bearer token and starts the armed job; the start waits until the
    // workstation that armed it confirms the challenge.
    const Json pairing = studio.monitor().enable();
    const std::string bearer = "Bearer " + pairing.at("token").get<std::string>();
    PhoneMonitor &monitor = studio.monitor();
    const auto phone = [&](const std::string &method, const std::string &path, const std::string &body) {
        http::Request r = request(method, path, body);
        r.headers.emplace_back("authorization", bearer);
        return monitor.handle(r);
    };
    CHECK(monitor.handle(request("GET", "/api/status")).status == 401);
    const Json phone_state = parsed(phone("GET", "/api/status", ""));
    CHECK(phone_state.at("armed") == Json(true));
    CHECK(!phone_state.contains("settings"));  // the phone's status is an allowlist
    const std::string epoch = phone_state.at("control_epoch").get<std::string>();
    std::atomic<int> phone_status{0};
    std::thread start([&] {
        Json action = Json::object();
        action["action"] = "start";
        action["control_epoch"] = epoch;
        action["as_of"] = phone_state.at("as_of");
        phone_status = phone("POST", "/api/action", action.dump()).status;
    });
    check["arm_id"] = arm_id;
    std::string challenge;
    CHECK(wait_until([&] {
        const Json seen = parsed(client.post("/api/arm/check", check));
        if (seen.contains("challenge") && seen.at("challenge").is_string()) challenge = seen.at("challenge").get<std::string>();
        return !challenge.empty();
    }, 5));
    Json confirm = Json::object();
    confirm["arm_id"] = arm_id;
    confirm["challenge"] = challenge;
    CHECK(client.post("/api/arm/confirm", confirm).status == 200);
    start.join();
    CHECK(phone_status == 200);
    CHECK(idle(client));
    CHECK(parsed(client.get("/api/status")).at("progress") == Json(100));
    CHECK(parsed(client.post("/api/arm/check", check)).at("armed") == Json(false));

    // Without the workstation's confirmation the phone's start expires and nothing runs.
    const std::string second = parsed(client.post("/api/arm", arm)).at("arm_id").get<std::string>();
    const size_t ran = parsed(client.get("/api/status")).at("log").size();
    Json action = Json::object();
    action["action"] = "start";
    const Json fresh = parsed(phone("GET", "/api/status", ""));
    action["control_epoch"] = fresh.at("control_epoch");
    action["as_of"] = fresh.at("as_of");
    const http::Response expired = phone("POST", "/api/action", action.dump());
    CHECK(expired.status == 400);
    CHECK(parsed(client.get("/api/status")).at("log").size() == ran);
    Json disarm = Json::object();
    disarm["arm_id"] = second;
    client.post("/api/disarm", disarm);
    // Disabling the listener ends the pairing.
    studio.monitor().disable();
    CHECK(phone("GET", "/api/status", "").status == 401);
}

// ---- the phone's jobs, monitor and pendant: test_phone_jobs.py, test_monitor.py, test_phone_pendant.py ------

struct Phone {
    Studio &studio;
    Client client{studio};
    std::string bearer;
    explicit Phone(Studio &s) : studio(s) {
        client.post("/api/connect", Json::parse(R"({"port": "simulator"})"));
        bearer = "Bearer " + studio.monitor().enable().at("token").get<std::string>();
    }
    http::Response get(const std::string &path, bool paired = true) {
        http::Request r = request("GET", path);
        if (paired) r.headers.emplace_back("authorization", bearer);
        return studio.monitor().handle(r);
    }
    // As the phone does, for a status that it has just read, unless the test says of which.
    http::Response post(const std::string &path, Json body, bool paired = true) {
        if (body.contains("control_epoch") && !body.contains("as_of")) body["as_of"] = studio.jobs().now();
        http::Request r = request("POST", path, body.dump());
        if (paired) r.headers.emplace_back("authorization", bearer);
        return studio.monitor().handle(r);
    }
    std::string epoch() { return text_of(parsed(get("/api/status")).at("control_epoch")); }
    http::Response action(const std::string &name) {
        Json body = Json::object();
        body["action"] = name;
        body["control_epoch"] = epoch();
        return post("/api/action", body);
    }
    std::string arm() {
        Json arm = Json::object();
        arm["project"] = sample();
        arm["confirmed"] = true;
        arm["phone_arm_challenge"] = true;
        const http::Response armed = client.post("/api/arm", arm);
        CHECK(armed.status == 200);
        return text_of(parsed(armed).at("arm_id"));
    }
    http::Response editor(const std::string &path, const std::string &arm_id, Json extra = Json::object()) {
        extra["arm_id"] = arm_id;
        return client.post("/api/" + path, extra);
    }
    bool active() { return parsed(client.get("/api/status")).at("active") == Json(true); }
    bool armed() { return parsed(get("/api/status")).at("armed") == Json(true); }
    static std::string text_of(const Json &value) { return value.is_string() ? value.get<std::string>() : std::string(); }
};

// The phone's Start on its own thread, waiting for the workstation; the challenge the workstation then sees.
struct PendingStart {
    std::thread worker;
    std::atomic<int> status{0};
    std::string challenge;
    PendingStart(Phone &phone, const std::string &arm_id) {
        const std::string epoch = phone.epoch();
        worker = std::thread([this, &phone, epoch] {
            Json body = Json::object();
            body["action"] = "start";
            body["control_epoch"] = epoch;
            status = phone.post("/api/action", body).status;
        });
        wait_until([&] {
            const Json seen = parsed(phone.editor("arm/check", arm_id));
            if (seen.contains("challenge") && seen.at("challenge").is_string()) challenge = seen.at("challenge").get<std::string>();
            return !challenge.empty();
        }, 2);
        CHECK(!challenge.empty());
    }
    int finish() {
        if (worker.joinable()) worker.join();
        return status;
    }
    ~PendingStart() {
        if (worker.joinable()) worker.join();
    }
};

Json with_challenge(const std::string &challenge) {
    Json extra = Json::object();
    extra["challenge"] = challenge;
    return extra;
}

void phone_jobs() {
    {
        // An armed preview starts once from the phone, after the workstation confirms.
        Studio studio(options());
        Phone phone(studio);
        CHECK(phone.action("start").status == 400);
        const std::string arm_id = phone.arm();
        CHECK(phone.armed());
        PendingStart start(phone, arm_id);
        CHECK(!phone.active());
        CHECK(phone.action("start").status == 400);  // a second Start while one waits
        CHECK(phone.editor("arm/confirm", arm_id, with_challenge(start.challenge)).status == 200);
        CHECK(start.finish() == 200);
        CHECK(!phone.armed());
        CHECK(phone.editor("arm/confirm", arm_id, with_challenge(start.challenge)).status == 400);
        CHECK(phone.action("start").status == 400);
    }
    {
        // Another tab cannot confirm, and an unconfirmed Start expires without moving anything.
        Studio studio(options());
        Phone phone(studio);
        const std::string arm_id = phone.arm();
        PendingStart start(phone, arm_id);
        CHECK(parsed(phone.editor("arm/check", "another-editor")).at("armed") == Json(false));
        CHECK(phone.editor("arm/confirm", "another-editor", with_challenge(start.challenge)).status == 400);
        CHECK(start.finish() == 400);
        CHECK(!phone.armed());
        CHECK(phone.editor("arm/confirm", arm_id, with_challenge(start.challenge)).status == 400);
        CHECK(!phone.active());
    }
    {
        // A new preview replaces the old one; the old page's late disarm and confirm do nothing to it.
        Studio studio(options());
        Phone phone(studio);
        const std::string first = phone.arm();
        PendingStart start(phone, first);
        const std::string replacement = phone.arm();
        CHECK(start.finish() == 400);
        CHECK(first != replacement);
        CHECK(parsed(phone.editor("disarm", first)).at("removed") == Json(false));
        CHECK(phone.editor("arm/confirm", replacement, with_challenge(start.challenge)).status == 400);
        CHECK(parsed(phone.editor("arm/check", replacement)).at("armed") == Json(true));
        CHECK(!phone.active());
    }
    {
        // Stop cancels a Start the workstation has not answered, at once.
        Studio studio(options());
        Phone phone(studio);
        const std::string arm_id = phone.arm();
        PendingStart start(phone, arm_id);
        const auto began = std::chrono::steady_clock::now();
        CHECK(phone.action("stop").status == 200);
        CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count() < 1.8);
        CHECK(start.finish() == 400);
        CHECK(phone.editor("arm/confirm", arm_id, with_challenge(start.challenge)).status == 400);
        CHECK(!phone.active());
    }
    {
        // A Start or a jog sent with the controls of before a stop is refused.
        Studio studio(options());
        Phone phone(studio);
        const std::string old = phone.epoch();
        CHECK(!parsed(phone.client.get("/api/status")).contains("control_epoch"));
        CHECK(phone.post("/api/action", Json::parse(R"({"action": "stop"})")).status == 200);
        CHECK(phone.epoch() != old);
        phone.arm();
        Json start = Json::object();
        start["action"] = "start";
        start["control_epoch"] = old;
        CHECK(phone.post("/api/action", start).status == 400);
        Json jog = Json::parse(R"({"action": "jog", "axis": "X", "distance": 0.1, "feed": 20,
                                   "request_id": "6f1f4b5e-3c3a-4b1e-9a77-2f1f1d6c0a11"})");
        jog["control_epoch"] = old;
        CHECK(phone.post("/api/pendant", jog).status == 400);
        CHECK(phone.armed());
        CHECK(!phone.active());
        CHECK(!parsed(phone.get("/api/status")).contains("arm_id"));
        const http::Response legacy = phone.post("/api/action", Json::parse(R"({"action": "resume"})"));
        CHECK(legacy.status == 400);
        CHECK_TEXT(error_of(legacy), "Update");
    }
    {
        // A surface probed at the workstation belongs to its work zero: what moves that from the phone forgets it.
        for (const char *action : {"zero", "home", "stop"}) {
            Studio studio(options());
            Phone phone(studio);
            studio.level_surface = Json::parse(R"({"offsets": [0, 0.1]})");
            Json body = Json::parse(R"({"request_id": "6f1f4b5e-3c3a-4b1e-9a77-2f1f1d6c0a12"})");
            body["action"] = action;
            body["control_epoch"] = phone.epoch();
            CHECK(phone.post(std::string(action) == "stop" ? "/api/action" : "/api/pendant", body).status == 200);
            CHECK(studio.level_surface.is_null());
        }
    }
    {
        // Ending the pairing cancels a Start that waits.
        Studio studio(options());
        Phone phone(studio);
        const std::string arm_id = phone.arm();
        PendingStart start(phone, arm_id);
        studio.monitor().disable();
        CHECK(start.finish() == 400);
        CHECK(phone.editor("arm/confirm", arm_id, with_challenge(start.challenge)).status == 400);
        CHECK(!phone.active());
    }
    {
        // A preview whose editor has gone quiet for eight seconds expires; a late check cannot revive it.
        std::atomic<double> now{100};
        Options o = options();
        o.clock = [&now] { return now.load(); };
        Studio studio(o);
        Phone phone(studio);
        const std::string arm_id = phone.arm();
        now = now.load() + 9;
        CHECK(parsed(phone.editor("arm/check", arm_id)).at("armed") == Json(false));
        CHECK(!phone.armed());
        CHECK(phone.action("start").status == 400);
    }
    {
        // The machine is checked again after the workstation confirms: here the controller has raised an alarm.
        std::vector<std::string> written;
        SyntheticGrbl *link = nullptr;
        MachineOptions machine = synthetic(&written, &link);
        Studio studio(options(true), machine);
        Client client{studio};
        CHECK(client.post("/api/connect", Json::parse(R"({"port": "KK-SYNTHETIC"})")).status == 200);
        CHECK(wait_until([&] { return parsed(client.get("/api/status")).at("ready") == Json(true); }));
        const std::string bearer = "Bearer " + studio.monitor().enable().at("token").get<std::string>();
        Json arm = Json::object();
        Json laser = sample();
        laser["mode"] = "laser";
        laser["power"] = 500;
        arm["project"] = laser;
        arm["confirmed"] = true;
        arm["phone_arm_challenge"] = true;
        const http::Response armed = client.post("/api/arm", arm);
        CHECK(armed.status == 200);
        const std::string arm_id = parsed(armed).contains("arm_id") ? text_value(parsed(armed).at("arm_id")) : std::string();
        http::Request look = request("GET", "/api/status");
        look.headers.emplace_back("authorization", bearer);
        const Json seen_by_phone = parsed(studio.monitor().handle(look));
        std::atomic<int> status{0};
        std::thread phone([&] {
            Json body = Json::object();
            body["action"] = "start";
            body["control_epoch"] = seen_by_phone.at("control_epoch");
            body["as_of"] = seen_by_phone.at("as_of");
            http::Request r = request("POST", "/api/action", body.dump());
            r.headers.emplace_back("authorization", bearer);
            status = studio.monitor().handle(r).status;
        });
        Json check = Json::object();
        check["arm_id"] = arm_id;
        std::string challenge;
        CHECK(wait_until([&] {
            const Json seen = parsed(client.post("/api/arm/check", check));
            if (seen.contains("challenge") && seen.at("challenge").is_string()) challenge = seen.at("challenge").get<std::string>();
            return !challenge.empty();
        }, 2));
        if (link) link->inject("ALARM:1");
        CHECK(wait_until([&] { return text_value(parsed(client.get("/api/status")).at("state")) == "Fault"; }));
        Json confirm = Json::object();
        confirm["arm_id"] = arm_id;
        confirm["challenge"] = challenge;
        CHECK(client.post("/api/arm/confirm", confirm).status == 200);
        phone.join();
        CHECK(status == 400);
        CHECK(parsed(client.post("/api/arm/check", check)).at("armed") == Json(false));
        CHECK(parsed(client.get("/api/status")).at("active") == Json(false));
    }
    {
        // An editor without the challenge neither arms nor disarms another tab's preview.
        Studio studio(options());
        Phone phone(studio);
        Json legacy = Json::object();
        legacy["project"] = sample();
        legacy["confirmed"] = true;
        CHECK(phone.client.post("/api/arm", legacy).status == 400);
        const std::string arm_id = phone.arm();
        CHECK(phone.client.post("/api/disarm", Json::object()).status == 400);
        CHECK(parsed(phone.editor("arm/check", arm_id)).at("armed") == Json(true));
        CHECK(parsed(phone.editor("disarm", arm_id)).at("removed") == Json(true));
        CHECK(!phone.armed());
    }
    {
        // Pause, resume and stop from the phone; nothing but those, and nothing unpaired.
        Studio studio(options());
        Phone phone(studio);
        studio.jobs().arm(std::vector<std::string>(100, "M5"), nullptr, false);
        {
            Hold machine(studio.device().lock);
            studio.jobs().start();
        }
        CHECK(phone.action("pause").status == 200);
        CHECK(text_value(parsed(phone.client.get("/api/status")).at("state")) == "Hold");
        CHECK(phone.action("resume").status == 200);
        CHECK(phone.action("stop").status == 200);
        CHECK(!phone.active());
        CHECK(phone.action("resume").status == 400);
        CHECK(phone.post("/api/action", Json::parse(R"({"action": "stop"})"), false).status == 401);
        CHECK(phone.action("home").status == 400);
        CHECK(phone.action("G1 X100").status == 400);
    }
    {
        // A start whose job no longer validates consumes the preview and moves nothing.
        Studio studio(options());
        Phone phone(studio);
        studio.jobs().arm({"M5"}, [] { throw kerfkite::ValueError("Changed setup"); }, false);
        bool refused = false;
        try {
            Hold machine(studio.device().lock);
            studio.jobs().start();
        } catch (const kerfkite::ValueError &) {
            refused = true;
        }
        CHECK(refused);
        CHECK(!phone.armed());
        CHECK(!phone.active());
    }
}

void monitor_app() {
    Studio studio(options());
    Phone phone(studio);
    CHECK(phone.get("/api/status", false).status == 401);
    http::Request wrong = request("GET", "/api/status");
    wrong.headers.emplace_back("authorization", "Bearer wrong");
    CHECK(studio.monitor().handle(wrong).status == 401);
    const http::Response snapshot = phone.get("/api/status");
    CHECK(snapshot.status == 200);
    CHECK(parsed(snapshot).at("simulated") == Json(true));
    CHECK(!parsed(snapshot).contains("settings"));
    bool no_store = false;
    for (const auto &h : snapshot.headers) no_store = no_store || (h.first == "Cache-Control" && h.second == "no-store");
    CHECK(no_store);
    for (const char *route : {"/api/run", "/api/command", "/api/connect", "/api/disconnect"})
        CHECK(phone.post(route, Json::object()).status == 404);
    http::Request post_status = request("POST", "/api/status", "{}");
    post_status.headers.emplace_back("authorization", phone.bearer);
    CHECK(studio.monitor().handle(post_status).status == 405);
    const http::Response page = phone.get("/", false);
    CHECK(page.status == 200);
    CHECK(page.body.find(phone.bearer.substr(7)) == std::string::npos);  // the page holds no secret
    bool frame_ancestors = false;
    for (const auto &h : page.headers) frame_ancestors = frame_ancestors || h.second.find("frame-ancestors") != std::string::npos;
    CHECK(frame_ancestors);
    CHECK(phone.get("/monitor.js", false).status == 200);
    CHECK(phone.get("/monitor.css", false).status == 200);
}

void pendant_actions() {
    Studio studio(options());
    Phone phone(studio);
    const auto pendant = [&](Json body, const char *id) {
        body["request_id"] = id;
        body["control_epoch"] = phone.epoch();
        return phone.post("/api/pendant", body);
    };
    // A step disarms a preview; the same request again is refused.
    studio.jobs().arm({"M5"}, nullptr, false);
    Json step = Json::parse(R"({"action": "jog", "axis": "X", "distance": 0.5, "feed": 100})");
    step["request_id"] = "0b8f6a3e-8f5d-4a59-9a39-6b1f0a2d7c11";
    step["control_epoch"] = phone.epoch();
    CHECK(phone.post("/api/pendant", step, false).status == 401);
    CHECK(phone.post("/api/pendant", step).status == 200);
    CHECK(!phone.armed());
    CHECK(idle(phone.client));
    CHECK_TEXT(error_of(phone.post("/api/pendant", step)), "already");
    // Only a single jog, home or zero, with exactly their fields and within the bounds.
    CHECK(pendant(Json::parse(R"({"action": "raw"})"), "1d6b7c1e-0f3a-4c5b-8d2e-7a9b0c1d2e31").status == 400);
    CHECK(pendant(Json::parse(R"({"action": "home", "value": "extra"})"), "1d6b7c1e-0f3a-4c5b-8d2e-7a9b0c1d2e32").status == 400);
    CHECK(pendant(Json::parse(R"({"action": "jog", "axis": "A", "distance": 1, "feed": 200})"), "1d6b7c1e-0f3a-4c5b-8d2e-7a9b0c1d2e33").status == 400);
    CHECK(pendant(Json::parse(R"({"action": "jog", "axis": "Y", "distance": 12, "feed": 100})"), "1d6b7c1e-0f3a-4c5b-8d2e-7a9b0c1d2e34").status == 400);
    CHECK(pendant(Json::parse(R"({"action": "jog", "axis": "X", "distance": 1, "feed": 100})"), "not a uuid").status == 400);
    // Nothing while a job runs.
    studio.jobs().arm(std::vector<std::string>(60, "M5"), nullptr, false);
    {
        Hold machine(studio.device().lock);
        studio.jobs().start();
    }
    CHECK(pendant(Json::parse(R"({"action": "zero"})"), "1d6b7c1e-0f3a-4c5b-8d2e-7a9b0c1d2e35").status == 400);
}

// The network delivers what a phone sent before its link was lost when the link comes back, long after the phone has
// said that it failed. A Stop is always done; what may move the machine only for a status of the last seconds.
void late_from_the_phone() {
    std::atomic<double> now{100};
    Options o = options();
    o.clock = [&now] { return now.load(); };
    Studio studio(o);
    Phone phone(studio);
    int sent = 0;
    const auto at_age = [&](const char *path, Json body, double age) {
        const Json seen = parsed(phone.get("/api/status"));
        body["request_id"] = "0b8f6a3e-8f5d-4a59-9a39-6b1f0a2d7d" + std::to_string(10 + sent++);
        body["control_epoch"] = seen.at("control_epoch");
        body["as_of"] = seen.contains("as_of") ? seen.at("as_of") : Json(now.load());
        now = now + age;
        return phone.post(path, body);
    };
    const Json jog = Json::parse(R"({"action": "jog", "axis": "X", "distance": 1, "feed": 1000})");
    CHECK(at_age("/api/pendant", jog, 5).status == 200);
    CHECK(idle(phone.client));
    const auto lines = [&] { return parsed(phone.client.get("/api/status")).at("log").size(); };
    const size_t before = lines();
    CHECK_TEXT(error_of(at_age("/api/pendant", jog, 7)), "too late");
    CHECK_TEXT(error_of(at_age("/api/pendant", Json::parse(R"({"action": "home"})"), 60)), "too late");
    CHECK_TEXT(error_of(at_age("/api/pendant", Json::parse(R"({"action": "zero"})"), -7)), "too late");
    // From an app or a page that does not say it, nobody knows.
    Json silent = jog;
    silent["request_id"] = "0b8f6a3e-8f5d-4a59-9a39-6b1f0a2d7d99";
    silent["control_epoch"] = phone.epoch();
    silent["as_of"] = Json();
    CHECK_TEXT(error_of(phone.post("/api/pendant", silent)), "too late");
    silent.erase("as_of");
    silent["request_id"] = "0b8f6a3e-8f5d-4a59-9a39-6b1f0a2d7d98";
    http::Request older = request("POST", "/api/pendant", silent.dump());
    older.headers.emplace_back("authorization", phone.bearer);
    CHECK_TEXT(error_of(studio.monitor().handle(older)), "older than Studio");
    CHECK(lines() == before);
    studio.jobs().arm(std::vector<std::string>(60, "M5"), nullptr, false);
    CHECK_TEXT(error_of(at_age("/api/action", Json::parse(R"({"action": "start"})"), 7)), "too late");
    CHECK(phone.armed());
    CHECK_TEXT(error_of(at_age("/api/action", Json::parse(R"({"action": "resume"})"), 7)), "too late");
    CHECK(at_age("/api/action", Json::parse(R"({"action": "stop"})"), 600).status == 200);
}

void pairing_routes() {
    Studio studio(options());
    Client{studio}.post("/api/connect", Json::parse(R"({"port": "simulator"})"));
    const auto pairing = [&](Json body, bool token = true) {
        http::Request r = request("POST", "/api/phone-monitor", body.dump());
        if (token) r.headers.emplace_back("x-studio-token", studio.token());
        return studio.handle(r);
    };
    CHECK(pairing(Json::parse(R"({"action": "enable"})"), false).status == 403);
    const Json first = parsed(pairing(Json::parse(R"({"action": "enable"})")));
    CHECK(first.at("enabled") == Json(true));
    CHECK(first.at("token") == parsed(pairing(Json::parse(R"({"action": "status"})"))).at("token"));
    http::Request old = request("GET", "/api/status");
    old.headers.emplace_back("authorization", "Bearer " + first.at("token").get<std::string>());
    CHECK(parsed(studio.monitor().handle(old)).at("pendant") == Json(true));
    CHECK(parsed(pairing(Json::parse(R"({"action": "disable"})"))).at("enabled") == Json(false));
    CHECK(studio.monitor().handle(old).status == 401);
    CHECK(parsed(pairing(Json::parse(R"({"action": "enable"})"))).at("token") != first.at("token"));
    pairing(Json::parse(R"({"action": "disable"})"));
    CHECK(pairing(Json::parse(R"({"action": "enable", "plaintext": "yes"})")).status == 400);
    CHECK(pairing(Json::parse(R"({"action": "open"})")).status == 400);
    // The order of the addresses offered for pairing: the routed one first, self-assigned ones last.
    const std::vector<std::string> listed = {"172.27.144.1", "192.168.0.243", "169.254.108.138", "127.0.0.1"};
    CHECK(PhoneMonitor::order_addresses(listed, "192.168.0.243") ==
          std::vector<std::string>({"192.168.0.243", "172.27.144.1", "169.254.108.138"}));
    CHECK(PhoneMonitor::order_addresses(listed, "10.0.0.7").front() == "10.0.0.7");
    CHECK(PhoneMonitor::order_addresses(listed, "") == std::vector<std::string>({"172.27.144.1", "192.168.0.243", "169.254.108.138"}));
    CHECK(PhoneMonitor::order_addresses({}, "").empty());
}

void design_routes() {
    Studio studio(options());
    Client client{studio};
    const Json square = Json::parse("[[0, 0], [20, 0], [20, 20], [0, 20], [0, 0]]");
    const Json overlap = Json::parse("[[10, 10], [30, 10], [30, 30], [10, 30], [10, 10]]");
    const auto area = [&](const char *action, double distance) {
        Json data = Json::object();
        data["action"] = action;
        data["distance"] = distance;
        Json first = Json::object(), second = Json::object();
        first["paths"] = Json::array({square});
        second["paths"] = Json::array({overlap});
        data["objects"] = std::string(action) == "offset" ? Json::array({first}) : Json::array({first, second});
        const Json paths = parsed(client.post("/api/geometry", data)).at("paths");
        double total = 0;  // holes run the other way: the signed areas add up to the region's
        for (const Json &ring : paths) {
            double twice = 0;
            for (size_t i = 0; i + 1 < ring.size(); ++i)
                twice += ring[i][0].get<double>() * ring[i + 1][1].get<double>() - ring[i + 1][0].get<double>() * ring[i][1].get<double>();
            total += twice / 2;
        }
        return -total;  // outer rings are clockwise, as cutting needs
    };
    CHECK(std::fabs(area("union", 0) - 700) < 1e-9);
    CHECK(std::fabs(area("difference", 0) - 300) < 1e-9);
    CHECK(std::fabs(area("intersection", 0) - 100) < 1e-9);
    CHECK(std::fabs(area("offset", 1) - (400 + 80 + 3.14159265)) < 0.01);
    CHECK_TEXT(error_of(client.post("/api/geometry", Json::parse(R"({"action": "slice", "objects": [{"paths": [[[0,0],[1,0],[1,1],[0,0]]]}]})"))),
               "Choose union");
    CHECK_TEXT(error_of(client.post("/api/geometry", Json::parse(R"({"action": "union", "objects": [{"paths": [[["a","b"],[1,2],[3,4],["a","b"]]]}]})"))),
               "XY");

    // An extrusion is a closed mesh with its holes.
    Json extrude = Json::object();
    extrude["paths"] = Json::array({square, Json::parse("[[5, 5], [5, 15], [15, 15], [15, 5], [5, 5]]")});
    extrude["height"] = 4;
    const Json prism = parsed(client.post("/api/extrude", extrude));
    CHECK(prism.at("height") == Json(4));
    CHECK_TEXT(prism.at("stl").get<std::string>(), "solid cnc_studio_text\nfacet normal 0 0 0\nouter loop\nvertex ");
    CHECK(prism.at("triangles").get<long long>() == 32);  // 8 cap triangles a side and 2 for each of the 8 walls
    CHECK_TEXT(error_of(client.post("/api/extrude", Json::parse(R"({"paths": [1]})"))), "Contours must be lists");

    // A sketch: the parameters resolve in the order the request wrote them, which decides which fault shows.
    const std::string sketch = R"({"points": [[0, 0], ["w", 0], ["w", "h"], [0, "h"]], "parameters": {"w": "h / 0", "h": "zz"}})";
    CHECK_TEXT(error_of(client.raw("/api/solid-cad/sketch-points", sketch)), "Unknown parameter: zz");
    const std::string reordered = R"({"points": [[0, 0], ["w", 0], ["w", "h"], [0, "h"]], "parameters": {"h": 5, "w": "h / 0"}})";
    CHECK_TEXT(error_of(client.raw("/api/solid-cad/sketch-points", reordered)), "Division by zero");
    const Json solved = parsed(client.raw("/api/solid-cad/sketch-points",
                                           R"({"points": [[0, 0], ["w", 0], ["w", 5], [0, 5]], "parameters": {"w": 12}, "fillets": [0, 1, 1, 0]})"));
    CHECK(solved.at("points")[1][0] == Json(12));
    CHECK(solved.at("outline").size() > 4);
    CHECK(solved.at("diagnostics").at("dof") == Json(6));  // eight coordinates, two driven by w

    // The binary stock preview.
    const auto packet = [](uint32_t count, const char *magic, uint32_t shape) {
        std::string bytes(magic, 8);
        const auto u32 = [&](uint32_t v) { for (int k = 0; k < 4; ++k) bytes += static_cast<char>((v >> (8 * k)) & 0xff); };
        const auto f64 = [&](double v) {
            uint64_t bits = 0;
            std::memcpy(&bits, &v, 8);
            for (int k = 0; k < 8; ++k) bytes += static_cast<char>((bits >> (8 * k)) & 0xff);
        };
        u32(count), u32(16), u32(shape);
        for (double v : {0.0, 0.0, 8.0, 8.0, 1.0, 60.0, 3.0}) f64(v);
        for (uint32_t i = 0; i < count; ++i)
            for (double v : {0.0, 2.0, 8.0, 2.0, -1.0, 0.0, -2.0}) f64(v);
        return bytes;
    };
    const std::string stock = "application/vnd.kerfkite.stock-v1";
    const http::Response preview = client.raw("/api/simulate", packet(1, "KKSTOCK1", 0), stock);
    CHECK(preview.status == 200);
    CHECK(parsed(preview).at("heights").size() == 16);
    CHECK_TEXT(error_of(client.raw("/api/simulate", packet(1, "KKOTHER0", 0), stock)), "Invalid stock preview header");
    CHECK_TEXT(error_of(client.raw("/api/simulate", packet(1, "KKSTOCK1", 9), stock)), "Invalid stock preview header");
    CHECK_TEXT(error_of(client.raw("/api/simulate", packet(1, "KKSTOCK1", 0).substr(0, 70), stock)), "Truncated");
    CHECK_TEXT(error_of(client.raw("/api/simulate", packet(1, "KKSTOCK1", 0) + "x", stock)), "length differs");

    // STEP exchange is not part of this program.
    CHECK_TEXT(error_of(client.raw("/api/solid-cad/step/export", R"({"surface": {}})")), "Open CASCADE");
    // The example assembly solves with its shaft in the bore.
    Json assembly = Json::object();
    assembly["assembly"] = parsed(client.get("/api/assembly/example"));
    assembly["mesh"] = false;
    const Json parts = parsed(client.post("/api/assembly/solve", assembly)).at("parts");
    CHECK(parts.at("Shaft").at("bounds")[2] == Json(-4));
}

void key_order_reading() {
    const KeyOrder text = key_order(R"({"b": 1, "a": {"z": 0, "y": [1, {"k": 2}], "z": 3}, "é": null})");
    CHECK(text.order() == Json::parse(R"(["b", "a", "é"])"));
    CHECK(text.member("a")->order() == Json::parse(R"(["z", "y"])"));
    CHECK(order_at(text, {"a", "y"}).is_null());
    CHECK(text.member("a")->member("y")->item(1)->order() == Json::parse(R"(["k"])"));
    CHECK(!key_order("{not json").object);
}

// ---- the pendant's HTTPS through the TLS relay ---------------------------------------------------------------

std::string relay_program;

std::string round_trip(int port, const std::string &raw);

// A stand-in for the relay: slow to start, and gone soon after.
void relay_that_ends() {
#ifndef _WIN32
    const std::filesystem::path script = std::filesystem::temp_directory_path() / ("kerfkite-relay-" + std::to_string(::getpid()) + ".sh");
    std::ofstream(script) << "#!/bin/sh\nsleep 1\necho fingerprint " << std::string(64, 'a') << "\necho port 9\nsleep 0.5\n";
    std::filesystem::permissions(script, std::filesystem::perms::owner_all);
    Options o = options();
    o.pendant_tls = script.string();
    Studio studio(o);
    const auto stop_takes = [&] {
        const auto begun = std::chrono::steady_clock::now();
        CHECK(studio.monitor().handle(request("POST", "/api/action", R"({"action": "stop"})")).status == 401);
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count();
    };
    // Whatever the workstation does about pairing meanwhile, a phone's request is looked at.
    std::string first;
    std::thread enabling([&] { first = studio.monitor().enable().at("token").get<std::string>(); });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(stop_takes() < 0.4);
    enabling.join();
    // The relay has ended by itself: no phone can reach the pairing, so it is off, and can be switched on again.
    const auto ends = std::chrono::milliseconds(1000);
    std::this_thread::sleep_for(ends);
    CHECK(studio.monitor().info().at("enabled") == Json(false));
    CHECK(studio.monitor().enable().at("token") != Json(first));
    std::this_thread::sleep_for(ends);
    CHECK(studio.monitor().enable().at("enabled") == Json(true));
    studio.monitor().disable();
    std::filesystem::remove(script);
#endif
}

void pendant_tls() {
    {
        // Without the relay, pairing is HTTP and says it cannot encrypt.
        Studio studio(options());
        const Json info = studio.monitor().info();
        CHECK(info.at("can_encrypt") == Json(false));
        const Json pairing = studio.monitor().enable();
        CHECK(pairing.at("scheme") == Json("http"));
        CHECK(pairing.at("encryption") == Json("none"));
        CHECK(pairing.at("fingerprint").is_null());
        studio.monitor().disable();
    }
    if (relay_program.empty()) {
        std::printf("pendant TLS: no relay program given, HTTPS checks skipped\n");
        return;
    }
    Options o = options();
    o.pendant_tls = relay_program;
    Studio studio(o);
    CHECK(studio.monitor().info().at("can_encrypt") == Json(true));
    const Json pairing = studio.monitor().enable();
    CHECK(pairing.at("scheme") == Json("https"));
    CHECK(pairing.at("encryption") == Json("pinned"));
    const std::string fingerprint = pairing.at("fingerprint").get<std::string>();
    CHECK(fingerprint.size() == 64 && fingerprint.find_first_not_of("0123456789abcdef") == std::string::npos);
    CHECK_TEXT(pairing.at("fragment").get<std::string>(), "&fp=" + fingerprint);
    const int port = static_cast<int>(pairing.at("port").get<long long>());
    CHECK(port > 0);
    // The relay speaks TLS only: plain HTTP on the phone's port gets no answer from the monitor app.
    const std::string plain = round_trip(port, "GET /api/status HTTP/1.1\r\nHost: x\r\n\r\n");
    CHECK(plain.find("HTTP/1.1 200") == std::string::npos && plain.find("401") == std::string::npos);
    // Encryption cannot change while a pairing is live; a second pairing has its own certificate.
    CHECK_TEXT(error_of_value(studio.monitor(), true), "Disable phone pairing");
    studio.monitor().disable();
    CHECK(round_trip(port, "GET / HTTP/1.1\r\n\r\n").empty());  // the relay ended with the pairing
    const Json again = studio.monitor().enable();
    CHECK(again.at("fingerprint").get<std::string>() != fingerprint);
    studio.monitor().disable();
    studio.monitor().set_plaintext(Json(true));
    CHECK(studio.monitor().enable().at("encryption") == Json("none"));
    studio.monitor().disable();
    // A port that another program holds is named: the certificate has nothing to do with it.
    http::Server taken("127.0.0.1", 0);
    o.monitor_host = "127.0.0.1";
    o.monitor_port = taken.port();
    Studio second(o);
    try {
        second.monitor().enable();
        CHECK(false);
    } catch (const kerfkite::ValueError &e) {
        CHECK_TEXT(std::string(e.what()), "Port " + std::to_string(taken.port()) + " may be in use");
    }
}

// ---- the HTTP server on the loopback interface -------------------------------------------------------------

std::string round_trip(int port, const std::string &raw) {
#ifdef _WIN32
    SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#else
    int s = ::socket(AF_INET, SOCK_STREAM, 0);
#endif
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<uint16_t>(port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    std::string reply;
    if (::connect(s, reinterpret_cast<sockaddr *>(&address), sizeof address) == 0) {
        ::send(s, raw.data(), static_cast<int>(raw.size()), 0);
        char buffer[4096];
        for (;;) {
            const auto n = ::recv(s, buffer, sizeof buffer, 0);
            if (n <= 0) break;
            reply.append(buffer, static_cast<size_t>(n));
        }
    }
#ifdef _WIN32
    ::closesocket(s);
#else
    ::close(s);
#endif
    return reply;
}

// A connection that sends nothing, for the server to wait on.
long long connect_only(int port) {
    const auto s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<uint16_t>(port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ::connect(s, reinterpret_cast<sockaddr *>(&address), sizeof address);
    return static_cast<long long>(s);
}

void send_only(long long s, const std::string &bytes) {
#ifdef _WIN32
    ::send(static_cast<SOCKET>(s), bytes.data(), static_cast<int>(bytes.size()), 0);
#else
    ::send(static_cast<int>(s), bytes.data(), bytes.size(), 0);
#endif
}

void close_only(long long s) {
#ifdef _WIN32
    ::closesocket(static_cast<SOCKET>(s));
#else
    ::close(static_cast<int>(s));
#endif
}

// The server goes only after the answers it started, which may use what its owner owns; a connection still
// sending its request does not hold it up for the 30 s read timeout.
void http_server_lifetime() {
    std::atomic<bool> entered{false}, answered{false};
    auto server = std::make_unique<http::Server>("127.0.0.1", 0);
    const int port = server->port();
    std::thread worker([&] {
        server->serve(
            [&](const http::Request &) {
                entered = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(400));
                answered = true;
                return http::Response::json("{}");
            },
            nullptr);
    });
    const long long idle = connect_only(port);  // accepted first: the server answers in arrival order
    std::string reply;
    std::thread asker([&] { reply = round_trip(port, "GET /slow HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"); });
    for (int i = 0; i < 2000 && !entered; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(entered);
    const auto start = std::chrono::steady_clock::now();
    server->stop();
    worker.join();
    server.reset();
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    CHECK(answered);
    CHECK(seconds < 5);
    asker.join();
    CHECK_TEXT(reply, "HTTP/1.1 200 OK");
    close_only(idle);
}

// Connections that send no request do not keep out one that has: with every place taken, the oldest gives way. A
// thread the system refuses costs that connection only.
void http_server_places() {
    http::Server server("127.0.0.1", 0);
    std::thread worker([&] { server.serve([](const http::Request &) { return http::Response::json("{}"); }, nullptr, 3); });
    const int port = server.port();
    std::vector<long long> idle;
    for (int i = 0; i < 3; ++i) idle.push_back(connect_only(port));
    for (int i = 0; i < 5; ++i) {
        CHECK_TEXT(round_trip(port, "POST /api/action HTTP/1.1\r\nHost: x\r\nContent-Length: 2\r\n\r\n{}"), "HTTP/1.1 200 OK");
        idle.push_back(connect_only(port));
    }
    // Nor do connections that were refused and still send.
    for (int i = 0; i < 80; ++i) {
        idle.push_back(connect_only(port));
        send_only(idle.back(), "nonsense");
    }
    CHECK_TEXT(round_trip(port, "GET / HTTP/1.1\r\nHost: x\r\n\r\n"), "HTTP/1.1 200 OK");
    for (const long long s : idle) close_only(s);
#if defined(__GLIBC__)
    for (int i = 0; i < 500 && round_trip(port, "GET / HTTP/1.1\r\nHost: x\r\n\r\n").empty(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    pthread_attr_t usual, refused;
    pthread_getattr_default_np(&usual);
    pthread_attr_init(&refused);
    pthread_attr_setstacksize(&refused, size_t(1) << 46);  // more than an address space holds
    pthread_setattr_default_np(&refused);
    CHECK(round_trip(port, "GET / HTTP/1.1\r\nHost: x\r\n\r\n").empty());
    pthread_setattr_default_np(&usual);
    pthread_attr_destroy(&refused);
    pthread_attr_destroy(&usual);
    CHECK_TEXT(round_trip(port, "GET / HTTP/1.1\r\nHost: x\r\n\r\n"), "HTTP/1.1 200 OK");
#endif
    server.stop();
    worker.join();
}

// With every place taken by a request that is being worked on, an urgent one is answered and any other is told so.
void http_server_busy() {
    http::Server server("127.0.0.1", 0);
    std::atomic<bool> over{false};
    std::atomic<int> working{0};
    std::thread worker([&] {
        server.serve(
            [&](const http::Request &request) {
                for (++working; request.path == "/slow" && !over;) std::this_thread::sleep_for(std::chrono::milliseconds(5));
                return http::Response::json("{}");
            },
            [](const http::Request &request) { return http::Allowance(1024, true, request.path == "/api/command"); }, 2);
    });
    const int port = server.port();
    std::string replies[2];
    std::vector<std::thread> askers;
    for (std::string &reply : replies) askers.emplace_back([&reply, port] { reply = round_trip(port, "GET /slow HTTP/1.1\r\nHost: x\r\n\r\n"); });
    for (int i = 0; i < 1000 && working < 2; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    for (int i = 0; i < 20; ++i) {
        CHECK_TEXT(round_trip(port, "POST /api/command HTTP/1.1\r\nHost: x\r\nContent-Length: 2\r\n\r\n{}"), "HTTP/1.1 200 OK");
        CHECK_TEXT(round_trip(port, "GET /slow HTTP/1.1\r\nHost: x\r\n\r\n"), "HTTP/1.1 503 ");
    }
    over = true;
    for (std::thread &asker : askers) asker.join();
    for (const std::string &reply : replies) CHECK_TEXT(reply, "HTTP/1.1 200 OK");
    server.stop();
    worker.join();
}

// Programs started at the same moment on several threads hold their own pipes and no other's: with a copy of the
// relay's input in another program, a pairing that ends would leave its relay running.
void child_processes() {
#ifdef __linux__
    // How many descriptors a program has: the count when it is started alone, whatever this one was started with.
    const auto descriptors = [](std::string &count) {
        ChildProcess child("/bin/sh", {"-c", "ls /proc/self/fd | wc -l; exec cat > /dev/null"});
        const bool told = child.readline(count, 20);
        child.close_input();
        return told && child.wait(20);
    };
    std::string alone;
    CHECK(descriptors(alone) && !alone.empty());
    std::atomic<int> wrong{0};
    std::vector<std::thread> threads;
    for (int k = 0; k < 6; ++k)
        threads.emplace_back([&] {
            for (int i = 0; i < 40; ++i) {
                std::string count;
                if (!descriptors(count) || count != alone) ++wrong;
            }
        });
    for (std::thread &t : threads) t.join();
    CHECK(wrong == 0);
#endif
}

// ---- the assistant server over standard input and output ---------------------------------------------------

// A client at the other end: next() gives each line to send, once the lines sent before have their answers.
class AssistantClient : public std::streambuf {
public:
    explicit AssistantClient(std::function<bool(std::string &)> next) : next_(std::move(next)) {}

private:
    std::function<bool(std::string &)> next_;
    std::string line_;
    int_type underflow() override {
        if (!next_(line_)) return traits_type::eof();
        line_ += '\n';
        setg(&line_[0], &line_[0], &line_[0] + line_.size());
        return traits_type::to_int_type(line_[0]);
    }
};

// What the server writes, a line at a time as it is flushed.
class AssistantAnswers : public std::streambuf {
public:
    int lines() {
        std::lock_guard<std::mutex> hold(lock_);
        return lines_;
    }
    bool wait(int count) {
        std::unique_lock<std::mutex> hold(lock_);
        return changed_.wait_for(hold, std::chrono::seconds(20), [&] { return lines_ >= count; });
    }

private:
    std::mutex lock_;
    std::condition_variable changed_;
    int lines_ = 0;
    int_type overflow(int_type c) override {
        std::lock_guard<std::mutex> hold(lock_);
        if (c == '\n') ++lines_;
        changed_.notify_all();
        return c;
    }
    std::streamsize xsputn(const char *text, std::streamsize size) override {
        for (std::streamsize i = 0; i < size; ++i) overflow(traits_type::to_int_type(text[i]));
        return size;
    }
};

// Each call runs on a thread of its own, which is given back when it has finished.
void assistant_calls() {
    mcp::Server assistant("KerfKite Studio", "1", "");
    mcp::Tool tool;
    tool.name = "nothing";
    tool.input_schema = "{\"type\":\"object\",\"properties\":{}}";
    tool.run = [](const Json &, mcp::Exchange &) {
        mcp::Result r;
        r.value = Json::object();
        return r;
    };
    assistant.add(tool);
    const auto mappings = [] {
        size_t count = 0;
        if (std::FILE *maps = std::fopen("/proc/self/maps", "r")) {  // Linux: each thread kept has two of its own
            for (int c; (c = std::fgetc(maps)) != EOF;) count += c == '\n';
            std::fclose(maps);
        }
        return count;
    };
    AssistantAnswers answers;
    const size_t before = mappings();
    size_t after = 0;
    int sent = 0;
    AssistantClient client([&](std::string &line) {
        CHECK(answers.wait(sent));
        if (sent == 500) after = mappings();
        if (sent == 500 || answers.lines() < sent) return false;
        line = sent++ ? "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"nothing\"}}"
                      : "{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},"
                        "\"clientInfo\":{\"name\":\"selftest\",\"version\":\"1\"}}}";
        return true;
    });
    std::istream in(&client);
    std::ostream out(&answers);
    mcp::serve_stdio(assistant, in, out);
    CHECK(answers.lines() == 500);
    CHECK(after < before + 200);
}

// A call the client gives up while its confirmation is open does nothing, however the question is then answered.
void assistant_cancelled() {
    mcp::Server assistant("KerfKite Studio", "1", "");
    std::atomic<int> moved{0}, refused{0};
    mcp::Tool tool;
    tool.name = "jog";
    tool.input_schema = "{\"type\":\"object\",\"properties\":{}}";
    tool.run = [&](const Json &, mcp::Exchange &exchange) {
        mcp::Result r;
        r.value = Json::object();
        try {
            if (exchange.confirm("Jog?") == "accept") ++moved;
        } catch (const std::exception &) {
            ++refused;
            throw;
        }
        return r;
    };
    assistant.add(tool);
    const auto call = [](const char *id) {
        return std::string("{\"jsonrpc\":\"2.0\",\"id\":") + id + ",\"method\":\"tools/call\",\"params\":{\"name\":\"jog\"}}";
    };
    const auto accept = [](int question) {
        return "{\"jsonrpc\":\"2.0\",\"id\":\"kerfkite-" + std::to_string(question) + "\",\"result\":{\"action\":\"accept\"}}";
    };
    const auto cancel = [](const char *id) {
        return std::string("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":") + id + "}}";
    };
    // Each line to send, and how many lines the server has written by then.
    const std::vector<std::pair<int, std::string>> script = {
        {0, "{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{\"elicitation\":{}},"
            "\"clientInfo\":{\"name\":\"selftest\",\"version\":\"1\"}}}"},
        {1, call("7")},       // the question
        {2, cancel("8")},     // another call's: nothing
        {2, cancel("7")},     // the question is withdrawn, and the call fails
        {4, accept(1)},       // too late
        {4, call("7")},       // the same id again is a new call
        {5, accept(2)},       // which goes ahead
        {6, call("\"a\"")},
        {7, accept(3)},
        {8, cancel("\"a\"")},  // over already
    };
    AssistantAnswers answers;
    size_t next = 0;
    AssistantClient client([&](std::string &line) {
        if (next == script.size()) return false;
        CHECK(answers.wait(script[next].first));
        line = script[next++].second;
        return true;
    });
    std::istream in(&client);
    std::ostream out(&answers);
    mcp::serve_stdio(assistant, in, out);
    CHECK(moved == 2 && refused == 1);
    CHECK(answers.lines() == 8);
}

void ports_as_given() {
    int port = -1;
    CHECK(http::parse_port("0", port) && port == 0 && http::parse_port("8765", port) && port == 8765 && http::parse_port("65535", port) && port == 65535);
    for (const char *wrong : {"", "65536", "70000", "8x", "-1", " 80", "+80", "99999999999", "http"}) CHECK(!http::parse_port(wrong, port));
}

void http_server() {
    Studio studio(options());
    http::Server server("127.0.0.1", 0);
    std::thread worker([&] {
        server.serve([&](const http::Request &r) { return studio.handle(r); }, [&](const http::Request &r) { return studio.body_limit(r); });
    });
    const int port = server.port();
    const std::string host = "Host: 127.0.0.1:" + std::to_string(port) + "\r\n";
    CHECK_TEXT(round_trip(port, "GET /api/session HTTP/1.1\r\n" + host + "\r\n"), "HTTP/1.1 200 OK");
    CHECK_TEXT(round_trip(port, "GET /api/session HTTP/1.1\r\n" + host + "\r\n"), "\"token\":\"" + studio.token() + "\"");
    // Another site cannot put the editor, whose buttons move a machine, in a frame under its own page.
    for (const char *path : {"/", "/app.js", "/api/session", "/none"}) {
        CHECK_TEXT(round_trip(port, std::string("GET ") + path + " HTTP/1.1\r\n" + host + "\r\n"), "\r\nContent-Security-Policy: frame-ancestors 'self'\r\n");
        CHECK_TEXT(round_trip(port, std::string("GET ") + path + " HTTP/1.1\r\n" + host + "\r\n"), "\r\nX-Frame-Options: SAMEORIGIN\r\n");
    }
    const std::string head = round_trip(port, "HEAD /app.js HTTP/1.1\r\n" + host + "\r\n");
    CHECK_TEXT(head, "Content-Type: text/javascript");
    CHECK(head.find("\r\n\r\n") + 4 == head.size());  // no body
    const std::string project = sample().dump();
    std::string chunked = "POST /api/generate HTTP/1.1\r\n" + host + "X-Studio-Token: " + studio.token() +
                          "\r\nContent-Type: application/json\r\nTransfer-Encoding: chunked\r\n\r\n";
    char size[32];
    std::snprintf(size, sizeof size, "%zx", project.size() / 2);
    chunked += std::string(size) + "\r\n" + project.substr(0, project.size() / 2) + "\r\n";
    std::snprintf(size, sizeof size, "%zx", project.size() - project.size() / 2);
    chunked += std::string(size) + "\r\n" + project.substr(project.size() / 2) + "\r\n0\r\n\r\n";
    CHECK_TEXT(round_trip(port, chunked), "\"lines\":[\"G21\"");
    // A body is kept only with the session's token: any web page can have the browser send one without it.
    http::Request posted;
    posted.method = "POST";
    posted.path = "/api/simulate";
    CHECK(!studio.body_limit(posted).keep);
    posted.headers.emplace_back("x-studio-token", studio.token());
    CHECK(studio.body_limit(posted).keep && studio.body_limit(posted).bytes == 36 * 1024 * 1024);
    CHECK_TEXT(round_trip(port, "POST /api/generate HTTP/1.1\r\n" + host + "Content-Type: text/plain\r\nContent-Length: 100000\r\n\r\n" + std::string(100000, 'x')), "Reload this page");
    // The same request a byte a chunk: any division of the body is the same body.
    std::string bytewise = chunked.substr(0, chunked.find("\r\n\r\n") + 4);
    for (const char c : project) bytewise += std::string("1;note\r\n") + c + "\r\n";
    CHECK_TEXT(round_trip(port, bytewise + "0\r\nX-Trailer: 1\r\n\r\n"), "\"lines\":[\"G21\"");
    // A chunk size that wraps round to a place before it is refused, not read again for ever.
    const std::string chunked_head = "POST /api/session HTTP/1.1\r\n" + host + "Transfer-Encoding: chunked\r\n\r\n";
    CHECK_TEXT(round_trip(port, chunked_head + "20\r\n" + std::string(32, 'A') + "\r\nffffffffffffffec\r\n"), "413");
    CHECK_TEXT(round_trip(port, chunked_head + "20\r\n" + std::string(32, 'A') + "\r\nfffffffffffffffec\r\n"), "400");
    CHECK_TEXT(round_trip(port, chunked_head + "2\r\nABC\r\n"), "400");
    CHECK_TEXT(round_trip(port, chunked_head + "2 \r\nAB\r\n"), "400");
    CHECK_TEXT(round_trip(port, chunked_head + std::string(9000, '0')), "400");
    CHECK_TEXT(round_trip(port, "POST /api/generate HTTP/1.1\r\n" + host + "Content-Length: 99999999\r\n\r\n"), "413");
    CHECK_TEXT(round_trip(port, "GET / HTTP/1.1\r\n" + host + "X-Long: " + std::string(70000, 'a') + "\r\n\r\n"), "431");
    CHECK_TEXT(round_trip(port, "NONSENSE\r\n\r\n"), "400");
    // A TLS handshake sent to the HTTP listener is refused at once: a pinned client then fails fast.
    CHECK_TEXT(round_trip(port, std::string("\x16\x03\x01\x00\x05hello", 10)), "400");
    server.stop();
    worker.join();
}

}  // namespace

// ---- STEP exchange: the routes' own checks, and the Open CASCADE add-on when it is built -------------------

std::string step_program;

std::string base64_text(const std::string &bytes) {
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < bytes.size(); i += 3) {
        unsigned v = static_cast<unsigned char>(bytes[i]) << 16;
        if (i + 1 < bytes.size()) v |= static_cast<unsigned char>(bytes[i + 1]) << 8;
        if (i + 2 < bytes.size()) v |= static_cast<unsigned char>(bytes[i + 2]);
        out += alphabet[(v >> 18) & 63];
        out += alphabet[(v >> 12) & 63];
        out += i + 1 < bytes.size() ? alphabet[(v >> 6) & 63] : '=';
        out += i + 2 < bytes.size() ? alphabet[v & 63] : '=';
    }
    return out;
}

std::string header_of(const http::Response &response, const char *name) {
    for (const auto &h : response.headers)
        if (h.first == name) return h.second;
    return std::string();
}

void step_without_open_cascade() {
    Options o = options();
    o.step_program.clear();
    Studio studio(o);
    Client client{studio};
    const std::string document = base64_text("ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\nENDSEC;\nEND-ISO-10303-21;\n");
    // The reference decodes the content before it asks for Open CASCADE.
    CHECK(error_of(client.post("/api/solid-cad/step/import", Json::object())) == "Select a STEP file up to 1.5 MB");
    CHECK(error_of(client.post("/api/solid-cad/step/import", Json::parse(R"({"content": "abc!"})"))) == "Invalid STEP file encoding");
    CHECK(error_of(client.post("/api/solid-cad/step/import", with(Json::object(), "content", Json(document)))) == kNoStep);
    CHECK(error_of(client.post("/api/solid-cad/step/export", Json::parse(R"({"content": 5})"))) == "Select a STEP file up to 1.5 MB");
    CHECK(error_of(client.post("/api/solid-cad/step/export", Json::object())) == kNoStep);
    CHECK(error_of(client.post("/api/solid-cad/exchange-stl", with(Json::object(), "content", Json(document)))) == kNoStep);
    // A solid feature of kind step names its feature.
    Json model = Json::parse(R"({"version": 1, "features": [{"id": "part", "kind": "step"}]})");
    model["features"][0]["content"] = document;
    CHECK(error_of(client.post("/api/solid-cad", with(Json::object(), "model", model))) == std::string("part: ") + kNoStep);
    model["features"][0]["content"] = 7;
    CHECK(error_of(client.post("/api/solid-cad", with(Json::object(), "model", model))) == "part: Select a STEP file up to 1.5 MB");
#ifndef _WIN32
    // An add-on that answers nothing: the request is refused, the server goes on. (true is in /usr/bin on Linux
    // and macOS alike.)
    o.step_program = "/usr/bin/true";
    Studio broken(o);
    Client second{broken};
    CHECK_TEXT(error_of(second.post("/api/solid-cad/step/import", with(Json::object(), "content", Json(document)))),
               "Open CASCADE could not translate this STEP shape");
    CHECK_TEXT(error_of(second.post("/api/solid-cad/step/export", Json::parse(R"({"model": {"version": 1, "features": [{"id": "b", "kind": "box", "size": [1, 2, 3]}]}})"))),
               "Could not translate the geometry to STEP");
    o.step_program = "/nonexistent/kerfkite-step";
    Studio missing(o);
    Client third{missing};
    CHECK_TEXT(error_of(third.post("/api/solid-cad/step/import", with(Json::object(), "content", Json(document)))), "could not be started");
#endif
}

void step_checks_of_the_text() {
    const auto refused = [](const std::string &raw) {
        try {
            StepExchange::check(raw);
        } catch (const std::exception &e) {
            return std::string(e.what());
        }
        return std::string();
    };
    const std::string good = "ISO-10303-21;\nDATA;\nENDSEC;\nEND-ISO-10303-21;\n";
    CHECK(refused(good).empty());
    CHECK(refused(" \r\n\t" + std::string("iso-10303-21;") + good.substr(13)).empty());  // stripped, any case
    CHECK(refused("ISO-10303-22;" + good.substr(13)) == "Supply an ISO 10303-21 STEP file up to 1.5 MB");
    CHECK(refused(good + std::string(1500001 - good.size(), ' ')) == "Supply an ISO 10303-21 STEP file up to 1.5 MB");
    CHECK(refused(good + std::string(101, ' ')) == "Incomplete STEP document or STEP entity budget exceeded");
    CHECK(refused("ISO-10303-21;" + std::string(35001, '=') + "END-ISO-10303-21;") == "Incomplete STEP document or STEP entity budget exceeded");
    CHECK(refused("ISO-10303-21;" + std::string(35000, '=') + "end-iso-10303-21;").empty());
    // _decode counts characters, not bytes: two million at most.
    const Json long_text(std::string(2000000, 'A'));
    CHECK(StepExchange::decode(&long_text).size() == 1500000);
    const Json longer(std::string(2000004, 'A'));
    bool too_long = false;
    try {
        StepExchange::decode(&longer);
    } catch (const kerfkite::ValueError &e) {
        too_long = std::string(e.what()) == "Select a STEP file up to 1.5 MB";
    }
    CHECK(too_long);
}

void step_with_open_cascade() {
    if (step_program.empty()) return;
    Options o = options();
    o.step_program = step_program;
    Studio studio(o);
    Client client{studio};
    // A part: a plate with a bore, written as STEP and read back.
    const Json plate = Json::parse(R"({"version": 1, "parameters": {"w": 40}, "features": [
        {"id": "base", "kind": "box", "size": ["w", 30, 6]},
        {"id": "bore", "kind": "cylinder", "op": "cut", "radius": 4, "height": 8, "origin": [20, 15, -1]}]})");
    const http::Response written = client.post("/api/solid-cad/step/export", with(Json::object(), "model", plate));
    CHECK(written.status == 200);
    CHECK(header_of(written, "Content-Type") == "model/step");
    CHECK(header_of(written, "Content-Disposition") == "attachment; filename=\"model.step\"");
    CHECK(written.body.compare(0, 13, "ISO-10303-21;") == 0);
    const Json content(base64_text(written.body));
    const http::Response read = client.post("/api/solid-cad/step/import", with(Json::object(), "content", content));
    CHECK(read.status == 200);
    const Json shape = parsed(read);
    CHECK(shape.is_object() && shape.at("solids") == Json(1) && shape.at("faces") == Json(7) && shape.at("solidOnly") == Json(true));
    const double volume = 40.0 * 30 * 6 - 3.141592653589793 * 16 * 6;
    CHECK(shape.is_object() && std::fabs(shape.at("volume").get<double>() - volume) < 1e-6 * volume);
    CHECK(shape.is_object() && std::fabs(shape.at("bounds")[3].get<double>() - 40) < 1e-6 && shape.at("triangles").size() > 10);
    // The same document as STL, and written again.
    const http::Response stl = client.post("/api/solid-cad/exchange-stl", with(Json::object(), "content", content));
    CHECK(stl.status == 200 && header_of(stl, "Content-Type") == "model/stl" && stl.body.size() == 84 + 50 * shape.at("triangles").size());
    const http::Response again = client.post("/api/solid-cad/step/export", with(Json::object(), "content", content));
    CHECK(again.status == 200 && again.body.compare(0, 13, "ISO-10303-21;") == 0);
    // The imported solid as a feature of another part.
    Json model = Json::parse(R"({"version": 1, "features": [{"id": "plate", "kind": "step"},
        {"id": "notch", "kind": "box", "op": "cut", "size": [5, 5, 10], "origin": [-1, -1, -2]}]})");
    model["features"][0]["content"] = content;
    const Json built = parsed(client.post("/api/solid-cad", with(Json::object(), "model", model)));
    CHECK(built.is_object() && built.contains("volume") && std::fabs(built.at("volume").get<double>() - (volume - 4 * 4 * 6)) < 0.5);
    // Every kind of feature: lofts, sketches with fillets and a cubic edge, revolutions, patterns and turns.
    const Json every = Json::parse(R"({"version": 1, "features": [
        {"id": "loft", "kind": "loft", "baseShape": "rectangle", "baseWidth": 30, "baseDepth": 20, "topShape": "circle", "topWidth": 12, "height": 15},
        {"id": "boss", "kind": "extrude", "height": 5, "origin": [0, 0, 15], "points": [[-8, -8], [8, -8], [8, 8], [-8, 8]], "fillets": [2, 0, 2, 0]},
        {"id": "curve", "kind": "extrude", "height": 3, "op": "cut", "origin": [0, 0, 18], "points": [[-3, -3], [3, -3], [3, 3]],
         "curves": [null, {"controls": [[5, -1], [5, 1]]}, null]},
        {"id": "ring", "kind": "revolve", "angle": 270, "op": "add", "points": [[16, 0], [18, 0], [18, 4], [16, 4]], "rotation": [0, 0, 45]},
        {"id": "pins", "kind": "cylinder", "radius": 1, "height": 30, "op": "cut", "origin": [10, 0, -5],
         "pattern": {"kind": "polar", "count": 4, "angle": 90}},
        {"id": "cone", "kind": "cylinder", "radius": 3, "topRadius": 1, "height": 4, "origin": [0, 0, 20],
         "pattern": {"kind": "linear", "count": 2, "step": [0, 0, 0.5]}},
        {"id": "ball", "kind": "sphere", "radius": 2, "op": "add", "origin": [0, 0, 25]}]})");
    const http::Response everything = client.post("/api/solid-cad/step/export", with(Json::object(), "model", every));
    CHECK(everything.status == 200);
    const Json part = parsed(client.post("/api/solid-cad/step/import", with(Json::object(), "content", Json(base64_text(everything.body)))));
    CHECK(part.is_object() && part.at("solids") == Json(1) && part.at("solidOnly") == Json(true) && part.at("faces").get<long long>() > 20);
    // A trimmed B-spline surface with a hole, and a joined sheet.
    const Json surface = Json::parse(R"({"surface": {"kind": "bspline", "poles": [[[0, 0, 0], [0, 10, 2], [0, 20, 0]], [[10, 0, 3], [10, 10, 5],
        [10, 20, 3]], [[20, 0, 0], [20, 10, 2], [20, 20, 0]]], "boundary": [[[0.1, 0.1], [0.9, 0.1], [0.9, 0.9], [0.1, 0.9]],
        [[0.4, 0.4], [0.4, 0.6], [0.6, 0.6], [0.6, 0.4]]]}})");
    // Spheres that other features cut keep the part that was left, however the cut lies.
    const std::pair<const char *, double> cut[] = {
        {R"([{"id": "a", "kind": "sphere", "radius": 8}, {"id": "b", "kind": "sphere", "radius": 8, "origin": [6, 0, 0]}])", 3294.5},
        {R"([{"id": "a", "kind": "sphere", "radius": 8}, {"id": "b", "kind": "sphere", "op": "cut", "radius": 8, "origin": [6, 0, 0]}])", 1149.8},
        {R"([{"id": "a", "kind": "sphere", "radius": 8}, {"id": "b", "kind": "cylinder", "op": "cut", "radius": 3, "height": 30, "origin": [3, 1, -10]}])", 1749.0},
        {R"([{"id": "a", "kind": "cylinder", "radius": 5.51, "height": 19.77, "rotation": [90, 0, 90], "origin": [0.93, -4.83, -1.93]},
             {"id": "b", "kind": "sphere", "radius": 6.18, "rotation": [90, 51.04, 0], "origin": [-0.73, 2.78, 0.71]}])", 2832.5},
        // One that comes back whole only as splines, and was refused.
        {R"([{"id": "a", "kind": "cylinder", "radius": 3, "height": 18, "rotation": [202, 0, 0], "origin": [-1, 0, 0]},
             {"id": "b", "kind": "sphere", "radius": 8, "rotation": [0, 0, 45], "origin": [-5, -5, -3]}])", 2551.5},
        // One whose measures differ by a little more than a thousandth when it is read back, which is no other shape.
        {R"([{"id": "a", "kind": "sphere", "radius": 7, "origin": [-1, -4, 1]}, {"id": "b", "kind": "sphere", "op": "intersect", "radius": 7, "origin": [-1, 3, -3]}])", 332.6},
        // One with a face that no mesh could be made of when it is read back.
        {R"([{"id": "a", "kind": "sphere", "radius": 5, "rotation": [45, 0, 45], "origin": [-3, -4, 0]},
             {"id": "b", "kind": "cylinder", "radius": 7, "topRadius": 3, "height": 8, "origin": [4, -3, 1]}])", 1130.1}};
    for (const auto &each : cut) {
        Json ball = Json::parse(R"({"version": 1})");
        ball["features"] = Json::parse(each.first);
        const http::Response out = client.post("/api/solid-cad/step/export", with(Json::object(), "model", ball));
        CHECK(out.status == 200);
        const double volume = parsed(client.post("/api/solid-cad/step/import", with(Json::object(), "content", Json(base64_text(out.body))))).at("volume").get<double>();
        const double meshed = parsed(client.post("/api/solid-cad", with(Json::object(), "model", ball))).at("volume").get<double>();
        CHECK(std::fabs(volume - each.second) < 1 && std::fabs(volume - meshed) < 0.01 * meshed);
    }
    // Three balls that Open CASCADE puts together as 702 cubic millimetres where 202 are left.
    Json wrong = Json::parse(R"({"version": 1, "features": [{"id": "a", "kind": "sphere", "radius": 4, "origin": [0, 1, -4]},
        {"id": "b", "kind": "sphere", "radius": 5, "rotation": [0, 101, 0], "origin": [4, -2, -5]}, {"id": "c", "kind": "sphere", "op": "cut", "radius": 8, "origin": [-1, 2, -5]}]})");
    const http::Response refused = client.post("/api/solid-cad/step/export", with(Json::object(), "model", wrong));
    CHECK(refused.status == 400 && refused.body.find("could not put this part together") != std::string::npos);
    // A shallow dish cut from a ball of 7.6 metres is thinner than the ball's flat faces are off, and is written.
    wrong["features"] = Json::parse(R"([{"id": "a", "kind": "sphere", "radius": 7600, "origin": [0, 0, 7600]}, {"id": "b", "kind": "cylinder", "op": "intersect", "radius": 200, "height": 2.6}])");
    CHECK(client.post("/api/solid-cad/step/export", with(Json::object(), "model", wrong)).status == 200);
    // The bounds are those of the shape that is left, not of the faces before they were cut.
    const Json rest = with(Json::object(), "model", Json::parse(R"({"version": 1, "features": [
        {"id": "a", "kind": "sphere", "radius": 9.6, "rotation": [0, 0, 128.16], "origin": [-5.48, 2.94, 2.46]},
        {"id": "b", "kind": "sphere", "op": "cut", "radius": 6.97, "rotation": [90, 133.09, -144.1], "origin": [-5.82, -4.27, 4.45]},
        {"id": "c", "kind": "box", "op": "cut", "size": [16.72, 8.98, 14.35], "rotation": [0, 126.64, 163.49], "origin": [4.47, -5.57, -5.18]}]})"));
    const Json own = parsed(client.post("/api/solid-cad", rest)).at("bounds");
    const Json exact = parsed(client.post("/api/solid-cad/step/import", with(Json::object(), "content", Json(base64_text(client.post("/api/solid-cad/step/export", rest).body))))).at("bounds");
    for (size_t i = 0; i < 6; ++i) CHECK(std::fabs(own.at(i).get<double>() - exact.at(i).get<double>()) < 0.05);
    const http::Response sheet = client.post("/api/solid-cad/step/export", surface);
    CHECK(sheet.status == 200);
    const Json face = parsed(client.post("/api/solid-cad/step/import", with(Json::object(), "content", Json(base64_text(sheet.body)))));
    CHECK(face.is_object() && face.at("faces") == Json(1) && face.at("solids") == Json(0) && face.at("solidOnly") == Json(false));
    CHECK(face.is_object() && std::fabs(face.at("bounds")[0].get<double>() - 2) < 0.2);
    const Json joined = Json::parse(R"({"surface": {"kind": "sheet", "axis": "u", "patches": [
        {"poles": [[[0, 0, 0], [0, 10, 0]], [[10, 0, 2], [10, 10, 2]]]},
        {"poles": [[[10, 0, 2], [10, 10, 2]], [[20, 0, 0], [20, 10, 0]]], "continuity": "position"}]}})");
    const http::Response two = client.post("/api/solid-cad/step/export", joined);
    CHECK(two.status == 200);
    const Json shell = parsed(client.post("/api/solid-cad/step/import", with(Json::object(), "content", Json(base64_text(two.body)))));
    CHECK(shell.is_object() && shell.at("faces") == Json(2));
    // The reference's refusals, in its order.
    CHECK(error_of(client.post("/api/solid-cad/step/export", Json::object())) == "Choose one part, surface or imported STEP document");
    Json both = surface;
    both["model"] = plate;
    CHECK(error_of(client.post("/api/solid-cad/step/export", both)) == "Choose one part, surface or imported STEP document");
    Json scripted = Json::parse(R"({"version": 1, "features": [{"id": "s", "kind": "script", "source": "cube([4, 3, 2]);"}]})");
    CHECK_TEXT(error_of(client.post("/api/solid-cad/step/export", with(Json::object(), "model", scripted))), "Script surfaces are tessellated");
    const Json damaged(base64_text("ISO-10303-21;\nthis is not STEP\nEND-ISO-10303-21;\n"));
    const std::string unread = error_of(client.post("/api/solid-cad/step/import", with(Json::object(), "content", damaged)));
    CHECK(unread == "Open CASCADE could not read this STEP document" || unread == "STEP contains no transferable geometry or too many roots");
    const Json empty(base64_text("ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\nENDSEC;\nEND-ISO-10303-21;\n"));
    CHECK_TEXT(error_of(client.post("/api/solid-cad/step/import", with(Json::object(), "content", empty))), "STEP");
}

int main(int argc, char **argv) {
    if (argc < 2 || argc > 4) {
        std::fprintf(stderr, "usage: kerfkite_server_selftest STATIC_DIR [PENDANT_TLS_RELAY|-] [STEP_ADD_ON]\n");
        return 2;
    }
    static_dir = argv[1];
    if (argc >= 3 && std::string(argv[2]) != "-") relay_program = argv[2];
    if (argc == 4) step_program = argv[3];
#ifdef _WIN32
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
#endif
    guards();
    malformed_bodies();
    simulator_run();
    stop_comes_first();
    synthetic_controller();
    levelling();
    relief_cutter_asked();
    phone_start();
    phone_jobs();
    monitor_app();
    pendant_actions();
    late_from_the_phone();
    pairing_routes();
    design_routes();
    key_order_reading();
    relay_that_ends();
    pendant_tls();
    http_server();
    ports_as_given();
    child_processes();
    assistant_calls();
    assistant_cancelled();
    http_server_lifetime();
    http_server_places();
    http_server_busy();
    step_checks_of_the_text();
    step_without_open_cascade();
    step_with_open_cascade();
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
