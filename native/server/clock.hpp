// Seconds that go on while the computer sleeps. A controller that has not been heard for so long is not the one the
// transport left: its job must not go on by itself when the lid is opened.
#ifndef KERFKITE_SERVER_CLOCK_HPP
#define KERFKITE_SERVER_CLOCK_HPP

#include <chrono>
#include <ctime>

namespace kerfkite {
namespace server {

inline double monotonic_seconds() {
    // std::chrono's steady clock stands still during sleep on Linux and macOS, and goes on in Windows.
#if defined(__linux__) && defined(CLOCK_BOOTTIME)
    timespec now{};
    if (clock_gettime(CLOCK_BOOTTIME, &now) == 0) return static_cast<double>(now.tv_sec) + static_cast<double>(now.tv_nsec) * 1e-9;
#elif defined(__APPLE__)
    timespec now{};
    if (clock_gettime(CLOCK_MONOTONIC, &now) == 0) return static_cast<double>(now.tv_sec) + static_cast<double>(now.tv_nsec) * 1e-9;
#endif
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace server
}  // namespace kerfkite

#endif
