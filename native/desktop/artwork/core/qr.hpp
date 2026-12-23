// QR codes, KerfKite's own encoder (ISO/IEC 18004), giving the same symbols as the web editor's.
#ifndef KERFKITE_DESKTOP_ARTWORK_QR_HPP
#define KERFKITE_DESKTOP_ARTWORK_QR_HPP

#include <string>
#include <vector>

namespace kerfkite {
namespace desktop {

// The dark modules row by row, without the quiet zone of four modules that must surround them. The smallest symbol
// with medium error correction, raised to a higher level where that symbol has the room. Text beyond printable ASCII
// is marked as UTF-8. Throws ValueError when the text does not fit a QR code.
std::vector<std::vector<bool>> qr_code(const std::string &text);

}  // namespace desktop
}  // namespace kerfkite

#endif
