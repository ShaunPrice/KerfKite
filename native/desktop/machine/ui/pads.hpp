// The gamepads of this computer, read by code of our own: evdev on Linux, XInput on Windows, the GameController
// framework on macOS. It only reads. What a pad may ask of the machine is in ../core/pendant.hpp.
#ifndef KERFKITE_DESKTOP_MACHINE_PADS_HPP
#define KERFKITE_DESKTOP_MACHINE_PADS_HPP

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../core/pendant.hpp"

namespace kerfkite {
namespace desktop {

class PadReader {
public:
    struct Name {
        std::string id, name;
    };
    virtual ~PadReader() = default;
    virtual std::vector<Name> list() = 0;  // those connected and laid out as a standard gamepad
    // As it is now; nothing once it is gone. It never waits.
    virtual std::optional<machine::PadState> read(const std::string &id) = 0;
};

std::unique_ptr<PadReader> system_pads();  // null where gamepads are not read

}  // namespace desktop
}  // namespace kerfkite

#endif
