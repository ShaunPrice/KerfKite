// Keyboard jogging and phone pairing: what a key asks for, a checked jog, and the pairing link
// (studio/static/pendant.js, phone-pairing.js, pairing-qr.js). No Qt here.
#ifndef KERFKITE_DESKTOP_MACHINE_PENDANT_HPP
#define KERFKITE_DESKTOP_MACHINE_PENDANT_HPP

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

// The private link for the phone, from /api/phone-monitor's answer and the address of this computer that the phone
// reaches; empty when pairing is off or the address is none.
std::string pairing_link(const Json &pairing, const std::string &address);
// The dark modules of the link's QR code by row; throws for anything but a pairing link.
std::vector<std::vector<bool>> pairing_code(const std::string &link);

}  // namespace machine
}  // namespace desktop
}  // namespace kerfkite

#endif
