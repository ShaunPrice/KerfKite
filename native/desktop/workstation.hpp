// The workstation behind the window: kerfkite-studio's own routes, asked in this process. Every check a browser's
// request meets (travel, head mode, work zero, the operator's confirmation) meets the window's too, and nothing
// listens on the network.
#ifndef KERFKITE_DESKTOP_WORKSTATION_HPP
#define KERFKITE_DESKTOP_WORKSTATION_HPP

#include <QObject>
#include <QThreadPool>
#include <atomic>
#include <functional>
#include <memory>
#include <string>

#include "kerfkite/json.hpp"
#include "studio.hpp"

namespace kerfkite {
namespace desktop {

class Workstation : public QObject {
    Q_OBJECT
public:
    explicit Workstation(bool enable_hardware, server::MachineOptions machine = server::MachineOptions(), QObject *parent = nullptr);
    // With the phone listener's address and port, and the programs beside this one, given (for tests).
    explicit Workstation(server::Options options, server::MachineOptions machine = server::MachineOptions(), QObject *parent = nullptr);
    ~Workstation() override;

    bool hardware() const { return hardware_; }
    // The TLS program beside this one (kerfkite-pendant-tls), or empty: phone pairing encrypted, and web addresses.
    const std::string &tls_program() const { return studio_.options().pendant_tls; }
    const server::Options &options() const { return studio_.options(); }
    // Asks on another thread, so that the window never waits; the answer comes back on the window's. An answer has
    // "error" when it was refused. What asks the machine is answered in turn; a calculation keeps none of that waiting.
    using Answer = std::function<void(const Json &)>;
    void ask(const char *method, const std::string &path, Json data, Answer answer);
    // The same for what moves or changes the machine: a stop asked for meanwhile takes its place. A hold does not queue
    // behind anything asked before it either.
    void command(const std::string &path, Json data, Answer answer);
    // Work that asks the design routes, any number of them, on threads of its own: a long calculation does not hold back
    // a command to the machine. What it throws is the answer's "error". A route answers in JSON; a file (STL, STEP) has
    // its bytes in "file"; a refusal is thrown.
    using Route = std::function<Json(const char *path, const Json &data)>;
    void work(std::function<Json(const Route &)> job, Answer answer);
    // On a thread of its own: a stop does not queue behind anything asked before it, and what is still queued is
    // not sent after it.
    void stop(Answer answer);
    bool idle() const { return ordinary_.activeThreadCount() == 0 && calculations_.activeThreadCount() == 0 && design_.activeThreadCount() == 0; }  // nothing asked is still to be answered
    // For an assistant's window: no phone can be paired with it, which would open a port on the network.
    void keep_to_itself() { alone_ = true; }
    bool alone() const { return alone_; }  // then no gamepad is read and no camera opened either
    // Ends what is under way: phone pairing is revoked, a running job is stopped and the controller disconnected.
    void close();

private:
    // `stops`: those counted when it was asked for; the server sends nothing to the machine that is older than a stop.
    Json call(const char *method, const std::string &path, const Json &data, const std::string &stops = std::string());
    void ask_on(QThreadPool &pool, const char *method, std::string path, Json data, Answer answer, bool until_stop);

    bool hardware_, alone_ = false;
    server::Studio studio_;
    std::atomic<unsigned> stops_{0};
    QThreadPool ordinary_, urgent_, calculations_, design_;
};

}  // namespace desktop
}  // namespace kerfkite

#endif
