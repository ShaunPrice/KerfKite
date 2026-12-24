// KerfKite Studio's local workstation server without Python: studio/server.py, its design routes
// (studio/design_api.py and the modules it registers) and the phone pendant, over the core. The editor in
// studio/static is served as it is.
#ifndef KERFKITE_SERVER_STUDIO_HPP
#define KERFKITE_SERVER_STUDIO_HPP

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include "http.hpp"
#include "kerfkite/json.hpp"
#include "machine.hpp"
#include "phone_jobs.hpp"

namespace kerfkite {
namespace server {

class PhoneMonitor;
class StepExchange;

struct Options {
    int port = 8765;
    bool enable_hardware = false;
    bool monitor = false;
    int monitor_port = 8766;
    std::string monitor_host = "0.0.0.0";  // the phone pendant's listener: every interface, so a phone on the LAN reaches it
    std::string pendant_tls;               // the pendant's TLS relay program (kerfkite-pendant-tls), or empty for HTTP only
    std::string monitor_cert, monitor_key; // an operator's certificate for the pendant, in place of one made for each pairing
    std::function<double()> clock;         // monotonic seconds for the phone's armed preview; the steady clock when empty
    bool monitor_plaintext = false;
    std::string static_dir;  // the editor's files (studio/static)
    std::string step_program;  // the Open CASCADE add-on (kerfkite-step), or empty: STEP exchange unavailable
};

using Route = std::function<http::Response(const http::Request &)>;

// The most bytes of /api/simulate's binary body, application/vnd.kerfkite.stock-v1: 200,000 segments
// (studio/static/stock-wire.js), and one byte more.
const char *const kStockMedia = "application/vnd.kerfkite.stock-v1";
const size_t kStockBinary = 76 + 200000 * 56 + 1;

// What the routes shared by Studio's servers need of the server they join: the workstation (Studio) and the
// hosted editor (WebApp) both answer the design routes, the machine profiles and job generation.
class RouteTable {
public:
    virtual ~RouteTable() = default;
    virtual void add(const std::string &method, const std::string &path, Route route) = 0;
    // The Open CASCADE add-on, for STEP exchange.
    virtual StepExchange &step() = 0;
};

class Studio : public RouteTable {
public:
    Studio(Options options, MachineOptions machine = MachineOptions());
    ~Studio();

    // The answer to one request: the workstation's checks, then the route.
    http::Response handle(const http::Request &request);
    // The largest body a request may carry; one without the session's token, which any web page can have the browser
    // send, is read without it.
    http::Allowance body_limit(const http::Request &request) const;

    const std::string &token() const { return token_; }
    Device &device() { return device_; }
    PhoneJobs &jobs() { return jobs_; }
    PhoneMonitor &monitor() { return *monitor_; }
    StepExchange &step() override { return *step_; }
    const Options &options() const { return options_; }

    void add(const std::string &method, const std::string &path, Route route) override;
    // A file of the editor, or 404.
    http::Response static_file(const std::string &relative) const;

    // Probe levelling: the plan and the surface measured with it, for one placement of the stock.
    std::mutex level_mutex;
    Json level_plan, level_surface;
    void forget_level();

private:
    // The answer before the own rules are named (handle).
    http::Response dispatch(const http::Request &request);
    Options options_;
    std::string token_;
    Device device_;
    PhoneJobs jobs_;
    std::unique_ptr<PhoneMonitor> monitor_;
    std::shared_ptr<StepExchange> step_;
    std::map<std::string, Route> routes_;
};

// Serves the workstation until the program is told to end (Ctrl+C, a log-out, a service being stopped). The machine is
// stopped then, before anything else: a controller left to itself would finish what it holds, spindle or beam on.
// With with_input, also when the program's input ends, as it does when the launcher that holds its other end is gone.
void serve_until_told(Studio &studio, http::Server &server, bool with_input = false);

// ---- helpers shared by the routes -----------------------------------------------------------------------

// A refusal with its own status, such as 415 for a body that is not declared as JSON.
struct HttpError : std::runtime_error {
    HttpError(int code, const std::string &message) : std::runtime_error(message), status(code) {}
    int status;
};
// request.get_json(): the body as JSON; 415 when it is not declared as JSON and 400 when it does not parse.
Json strict_json(const http::Request &request);

// request.get_json(silent=True): the body as JSON when it is declared as JSON and parses, else null.
Json json_body(const http::Request &request);
// payload(*required) of the machine routes: a JSON object holding the required fields.
Json payload(const http::Request &request, std::initializer_list<const char *> required = {});
// A JSON response of a value the core or a route built.
http::Response json_response(const Json &value);
// A member of an object, or null.
const Json *member(const Json &object, const char *name);
bool truthy(const Json *value);
// cam.number(value, name, low, high).
double number(const Json *value, const std::string &name, double low, double high);

// The design routes (studio/design_api.py and what it registers), and the routes every server has: the machine
// profiles (GET /api/profiles) and job generation (POST /api/generate, the request's JSON as request.get_json()
// takes it when strict, else payload()'s object).
void add_design_routes(RouteTable &routes);
void add_cam_routes(RouteTable &routes, bool strict);
void add_machine_routes(Studio &studio);
// The stops counted when a request was asked for: X-KerfKite-Stops, from a window that keeps its commands in a
// queue, or else now. still_wanted refuses, with the controller held, what was asked for before a stop.
unsigned stops_before(Studio &studio, const http::Request &request);
void still_wanted(Studio &studio, unsigned stops);
// A probing program for a Grbl-family controller, begun as every job is: a macro may have left another work
// coordinate system or inverse-time feed behind, or the spindle on, and work zero is set in G54.
std::vector<std::string> in_known_modes(const std::vector<std::string> &lines);
// Solid features of kind step: tessellated through the add-on, after cad_exchange.step_manifold's checks.
void use_step_mesher(const std::shared_ptr<StepExchange> &step);

}  // namespace server
}  // namespace kerfkite

#endif
