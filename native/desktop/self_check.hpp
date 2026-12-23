// kerfkite-desktop --self-check: proves an installation, without showing a window. The installers' checks run it.
#ifndef KERFKITE_DESKTOP_SELF_CHECK_HPP
#define KERFKITE_DESKTOP_SELF_CHECK_HPP

namespace kerfkite {
namespace desktop {

// One line for each part, "ok", "none" or "FAILED", on standard output. 0 when everything the program needs works.
int self_check();

}  // namespace desktop
}  // namespace kerfkite

#endif
