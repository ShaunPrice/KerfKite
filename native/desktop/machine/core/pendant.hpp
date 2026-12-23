// Keyboard and gamepad jogging and phone pairing: what a key or a stick asks for, a checked jog, and the pairing link
// (studio/static/pendant.js, phone-pairing.js, pairing-qr.js). No Qt here.
#ifndef KERFKITE_DESKTOP_MACHINE_PENDANT_HPP
#define KERFKITE_DESKTOP_MACHINE_PENDANT_HPP

#include <array>
#include <string>
#include <vector>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace machine {

// ["X", -1] for "ArrowLeft" and so on; null for a key that does not jog.
Json jog_of_key(const std::string &key);
// The /api/command request of one jog; throws unless axis, step and feed are ones a pendant may ask for.
Json jog_command(const Json &intent, double step, double feed);

// A gamepad as it is now, laid out as browsers lay out a "standard" one. Only these buttons are looked at: 0 the lower
// face button, 1 the right one, 4 and 5 the shoulders, 9 start or menu.
struct PadState {
    std::array<double, 4> axes{};  // left X and Y, right X and Y, -1 to 1; right and down are positive
    std::array<bool, 10> buttons{};
};
constexpr size_t kPadStop = 1, kPadHold = 9;
// The one axis the sticks ask for while the hold-to-jog button is down, as jog_of_key; null for none. `mapping` is "xy",
// or "xyz" with Z on the right stick.
Json jog_of_pad(const PadState &pad, const std::string &mapping, int hold_button);

// What a gamepad asks for from one look at it to the next. A jog is one step, 1 mm at most: the hold-to-jog button has
// to be let go once after the pendant is switched on, then held with the stick centred, then the stick pushed; and the
// stick centred again before another step.
class PadRules {
public:
    enum class Ask { Nothing, Jog, Stop, Hold };
    struct Asked {
        Ask what = Ask::Nothing;
        Json intent;
        double step = 0;
    };
    void start();                          // the pendant was switched on
    void relisted() { let_go_ = true; }    // the gamepads were looked for again
    // `now` in milliseconds. Without `free` (something is being typed, or a jog is under way) nothing is jogged, while
    // stop and feed hold are heard at every look. Either must have been seen up once: one that is stuck down when the
    // pendant is switched on asks for nothing, and nothing is jogged with it.
    Asked look(double now, const PadState &pad, const std::string &mapping, int hold_button, double step, double feed, bool free);

private:
    bool let_go_ = true, centre_ = true, stop_down_ = true, hold_down_ = true;
    double next_ = 0;
};

// The private link for the phone, from /api/phone-monitor's answer and the address of this computer that the phone
// reaches; empty when pairing is off or the address is none.
std::string pairing_link(const Json &pairing, const std::string &address);
// The dark modules of the link's QR code by row; throws for anything but a pairing link.
std::vector<std::vector<bool>> pairing_code(const std::string &link);

}  // namespace machine
}  // namespace desktop
}  // namespace kerfkite

#endif
