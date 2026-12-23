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
    ~Workstation() override;

    bool hardware() const { return hardware_; }
    // Asks on another thread, so that the window never waits; the answer comes back on the window's. An answer has
    // "error" when it was refused.
    using Answer = std::function<void(const Json &)>;
    void ask(const char *method, const std::string &path, Json data, Answer answer);
    // The same for what moves or changes the machine: a stop asked for meanwhile takes its place.
    void command(const std::string &path, Json data, Answer answer);
    // On a thread of its own: a stop does not queue behind anything asked before it, and what is still queued is
    // not sent after it.
    void stop(Answer answer);
    bool idle() const { return ordinary_.activeThreadCount() == 0; }  // nothing asked is still to be answered
    // For an assistant's window: no phone can be paired with it, which would open a port on the network.
    void keep_to_itself() { alone_ = true; }
    // Ends what is under way: a running job is stopped and the controller disconnected.
    void close();

private:
    Json call(const char *method, const std::string &path, const Json &data);
    void ask_on(QThreadPool &pool, const char *method, std::string path, Json data, Answer answer, bool until_stop);

    bool hardware_, alone_ = false;
    server::Studio studio_;
    std::atomic<unsigned> stops_{0};
    QThreadPool ordinary_, urgent_;
};

}  // namespace desktop
}  // namespace kerfkite

#endif
