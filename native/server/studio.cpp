// The workstation server: the request checks of studio/server.py's create_app, its base routes, and main().
// See studio.hpp.
#include "studio.hpp"

#include <cstdlib>

#include <atomic>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstring>
#include <ctime>
#include <set>
#include <stdexcept>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "kerfkite/cam.hpp"
#include "kerfkite/errors.hpp"
#include "kerfkite/number_text.hpp"
#include "kerfkite/solid_cad.hpp"
#include "project.hpp"
#include "os_random.hpp"
#include "phone_monitor.hpp"
#include "static_files.hpp"
#include "setup_routes.hpp"
#include "step_exchange.hpp"

namespace kerfkite {
namespace server {

using json = Json;

namespace {

// The machine-control routes that hold the controller for the whole request. /api/run, /api/arm and
// /api/level/probe work their job out first and hold it only then: a stop does not wait for a calculation.
const std::set<std::string> kLockedRoutes = {"/api/connect", "/api/disconnect", "/api/disarm", "/api/command", "/api/head",
                                             "/api/level/collect", "/api/level/clear",
                                             "/api/setup/probe", "/api/setup/setting", "/api/setup/macro"};

const size_t kMaxContent = 8 * 1024 * 1024;
const size_t kStockJson = 36 * 1024 * 1024;

std::string host_name(const http::Request &request) {
    const std::string *host = request.header("host");
    if (!host) return "127.0.0.1";
    return host->substr(0, host->find(':'));
}

}  // namespace

Json json_body(const http::Request &request) {
    const std::string type = request.media_type();
    const bool declared = type == "application/json" ||
                          (type.compare(0, 12, "application/") == 0 && type.size() > 5 && type.compare(type.size() - 5, 5, "+json") == 0);
    if (!declared) return json();
    try {
        return json::parse(request.body);
    } catch (const std::exception &) {
        return json();
    }
}

Json strict_json(const http::Request &request) {
    const std::string type = request.media_type();
    const bool declared = type == "application/json" ||
                          (type.compare(0, 12, "application/") == 0 && type.size() > 5 && type.compare(type.size() - 5, 5, "+json") == 0);
    if (!declared)
        throw HttpError(415, "Did not attempt to load JSON data because the request Content-Type was not 'application/json'.");
    try {
        return json::parse(request.body);
    } catch (const std::exception &) {
        throw HttpError(400, "The request body is not valid JSON");
    }
}

Json payload(const http::Request &request, std::initializer_list<const char *> required) {
    // Machine-control routes accept only a JSON object; anything else is a 400, never a 500.
    json data = json_body(request);
    if (!data.is_object()) throw ValueError("Send a JSON object");
    std::string missing;
    for (const char *key : required)
        if (!data.contains(key)) missing += (missing.empty() ? "" : ", ") + std::string(key);
    if (!missing.empty()) throw ValueError("Missing field: " + missing);
    return data;
}

http::Response json_response(const Json &value) { return http::Response::json(value.dump()); }

const Json *member(const Json &object, const char *name) {
    if (!object.is_object()) return nullptr;
    const auto found = object.find(name);
    return found == object.end() ? nullptr : &*found;
}

bool truthy(const Json *value) {
    if (!value || value->is_null()) return false;
    if (value->is_boolean()) return value->get<bool>();
    if (value->is_number()) return value->get<double>() != 0;
    if (value->is_string()) return !value->get<std::string>().empty();
    if (value->is_array() || value->is_object()) return !value->empty();
    return true;
}

namespace {

std::string python_number_text(double value) {
    // {low} and {high} of cam.number's message: Python's str of an int or a float.
    if (value == std::floor(value) && std::fabs(value) < 1e15) return std::to_string(static_cast<long long>(value));
    return text::repr(value);
}

}  // namespace

double number(const Json *value, const std::string &name, double low, double high) {
    return detail::number(value, name, low, high, python_number_text(low), python_number_text(high));
}

void use_step_mesher(const std::shared_ptr<StepExchange> &step) {
    // cad_exchange.step_manifold's order: the content's checks before Open CASCADE.
    set_step_mesher([step](const Json &content) {
        const std::string raw = StepExchange::decode(&content);
        if (!step->available()) throw ValueError(kNoStep);
        StepExchange::check(raw);
        return step->inspect(raw);
    });
}

Studio::Studio(Options options, MachineOptions machine)
    : options_(std::move(options)), token_(token_urlsafe(32)), device_(std::move(machine)), jobs_(device_, options_.enable_hardware, 1.8, options_.clock) {
    monitor_ = std::make_unique<PhoneMonitor>(device_, jobs_, options_.static_dir, options_.monitor_port, options_.monitor_plaintext,
                                              options_.enable_hardware, options_.monitor_host, options_.pendant_tls, options_.monitor_cert,
                                              options_.monitor_key);
    monitor_->zero_may_move = [this] { forget_level(); };
    step_ = std::make_shared<StepExchange>(options_.step_program);
    use_step_mesher(step_);
    add("GET", "/api/session", [this](const http::Request &) {
        json out = json::object();
        out["token"] = token_;
        out["version"] = KERFKITE_VERSION;
        out["depth_paths"] = true;
        out["advanced_cam"] = true;
        out["holding_tabs"] = true;
        out["laser_patterns"] = true;
        out["router_entries"] = true;
        out["stock_wire_v1"] = true;
        out["phone_arm_challenge"] = true;
        out["rotary_stream"] = true;
        out["probe_leveling"] = true;
        out["pcb_import"] = true;
        out["relief_map"] = 1024;
        out["machine_readback"] = true;
        out["hardware_enabled"] = options_.enable_hardware;
        return json_response(out);
    });
    add_design_routes(*this);
    add_cam_routes(*this, false);
    add_machine_routes(*this);
    add_setup_routes(*this);
}

Studio::~Studio() {
    try {
        monitor_->disable();
        device_.disconnect();
    } catch (...) {
    }
}

void Studio::add(const std::string &method, const std::string &path, Route route) { routes_[method + " " + path] = std::move(route); }

http::Response Studio::static_file(const std::string &relative) const { return server::static_file(options_.static_dir, relative); }

void Studio::forget_level() {
    std::lock_guard<std::mutex> hold(level_mutex);
    level_plan = json();
    level_surface = json();
}

http::Allowance Studio::body_limit(const http::Request &request) const {
    const std::string *given = request.header("x-studio-token");
    const bool ours = given && same_secret(*given, token_);
    if (request.path == "/api/simulate") return {request.media_type() == kStockMedia ? kStockBinary : kStockJson, ours};
    return {kMaxContent, ours, request.path == "/api/command" || request.path == "/api/status" || request.path == "/api/disconnect"};
}

// With KERFKITE_PARITY set in its environment, the server names in a header the core's own rules it answered a
// request by (own_rule, kerfkite/cam.hpp), for validation/server_route_parity.py, which compares it with the Python
// reference that does not share them.
http::Response Studio::handle(const http::Request &request) {
    static const bool parity = [] {
        const char *value = std::getenv("KERFKITE_PARITY");
        return value && *value && std::string(value) != "0";
    }();
    take_own_rules();
    http::Response response = dispatch(request);
    // No other site may show the editor in a frame of its own and have its buttons pressed unseen.
    response.set("Content-Security-Policy", "frame-ancestors 'self'");
    response.set("X-Frame-Options", "SAMEORIGIN");
    response.set("X-Content-Type-Options", "nosniff");
    const std::vector<std::string> rules = take_own_rules();
    if (parity && !rules.empty()) {
        std::string named;
        for (const std::string &rule : rules) named += (named.empty() ? "" : "; ") + rule;
        response.set("X-KerfKite-Own-Rule", named);
    }
    return response;
}

http::Response Studio::dispatch(const http::Request &request) {
    // Local UI only. Host validation blocks DNS rebinding; the token prevents cross-origin writes.
    const std::string host = host_name(request);
    if (host != "127.0.0.1" && host != "localhost") return http::Response::error(403, "Use localhost on the Raspberry Pi");
    const bool post = request.method == "POST";
    if (post) {
        const std::string *given = request.header("x-studio-token");
        if (!same_secret(given ? *given : std::string(), token_)) return http::Response::error(403, "Reload this page before using controls");
    }
    const bool get = request.method == "GET" || request.method == "HEAD";
    const auto found = routes_.find((get ? std::string("GET") : request.method) + " " + request.path);
    try {
        if (found != routes_.end()) {
            if (post && kLockedRoutes.count(request.path)) {
                Hold machine(device_.lock);
                return found->second(request);
            }
            return found->second(request);
        }
        if (get) return static_file(request.path == "/" ? std::string("index.html") : request.path.substr(1));
        return http::Response::error(405, "The method is not allowed for the requested URL.");
    } catch (const HttpError &e) {
        return http::Response::error(e.status, e.what());
    } catch (const ValueError &e) {
        return http::Response::error(400, e.what());
    } catch (const RuntimeError &e) {
        return http::Response::error(400, e.what());
    } catch (const NotPorted &e) {
        return http::Response::error(400, e.what());
    } catch (const std::bad_alloc &) {
        return http::Response::error(500, "The request needs more memory than is available");
    } catch (const std::exception &e) {
        return http::Response::error(500, std::string("Internal error: ") + e.what());
    }
}

// ---- until told to end -----------------------------------------------------------------------------------------

namespace {

std::mutex telling;  // held while the two are used: they are gone once the server has ended
Studio *told_studio = nullptr;
http::Server *told_server = nullptr;

void end_now() {
    std::lock_guard<std::mutex> hold(telling);
    if (!told_server) return;
    try {
        told_studio->device().disconnect();
    } catch (...) {
    }
    told_server->stop();
}

#ifdef _WIN32
// Windows calls this on a thread of its own, and ends the program once it returns from a closed window or a log-out.
BOOL WINAPI told(DWORD) {
    end_now();
    return TRUE;
}
#else
int told[2] = {-1, -1};
std::atomic<std::time_t> first_told{0};

// Told again, it ends at once, but only when it has had time to stop the machine: at a log-out the system and the
// launcher tell it within a moment of one another.
void tell(int number) {
    const std::time_t now = std::time(nullptr), first = first_told;
    if (!first) {
        first_told = now;
        const char byte = 1;
        if (::write(told[1], &byte, 1) != 1) std::_Exit(1);
    } else if (now - first >= 4 || now < first) {
        std::signal(number, SIG_DFL);
        ::raise(number);
    }
}
#endif

// Whoever started the server holds the other end of its input, which closes with that program, however it ends. Read
// without the C library, whose streams a thread that waits in them would keep locked when the program goes.
void until_input_ends() {
    char byte[64];
#ifdef _WIN32
    DWORD got = 0;
    while (ReadFile(GetStdHandle(STD_INPUT_HANDLE), byte, sizeof byte, &got, nullptr) && got > 0) {
    }
#else
    for (ssize_t got = 1; got > 0 || (got < 0 && errno == EINTR);) got = ::read(STDIN_FILENO, byte, sizeof byte);
#endif
    end_now();
}

}  // namespace

void serve_until_told(Studio &studio, http::Server &server, bool with_input) {
    {
        std::lock_guard<std::mutex> hold(telling);
        told_studio = &studio;
        told_server = &server;
    }
    if (with_input) std::thread(until_input_ends).detach();
#ifdef _WIN32
    SetConsoleCtrlHandler(told, TRUE);
#else
    first_told = 0;
    if (::pipe(told) != 0) throw std::runtime_error("Out of file descriptors");
    std::thread waiting([] {
        char byte = 0;
        while (::read(told[0], &byte, 1) < 0 && errno == EINTR) {
        }
        if (byte) end_now();
    });
    for (const int signal : {SIGTERM, SIGINT, SIGHUP}) {
        const auto before = std::signal(signal, tell);
        if (before == SIG_IGN) std::signal(signal, SIG_IGN);  // started to outlast its terminal, as nohup does
    }
#endif
    server.serve([&](const http::Request &r) { return studio.handle(r); }, [&](const http::Request &r) { return studio.body_limit(r); });
#ifdef _WIN32
    SetConsoleCtrlHandler(told, FALSE);
#else
    for (const int signal : {SIGTERM, SIGINT, SIGHUP})
        if (std::signal(signal, SIG_DFL) == SIG_IGN) std::signal(signal, SIG_IGN);
    const char over = 0;
    (void)!::write(told[1], &over, 1);
    waiting.join();
    ::close(told[0]);
    ::close(told[1]);
#endif
    std::lock_guard<std::mutex> hold(telling);
    told_studio = nullptr;
    told_server = nullptr;
}

}  // namespace server
}  // namespace kerfkite
