// A quote and the design on A4 landscape, on a printer or as a PDF file.
#ifndef KERFKITE_DESKTOP_MACHINING_PRINTING_HPP
#define KERFKITE_DESKTOP_MACHINING_PRINTING_HPP

#include <QPagedPaintDevice>
#include <QString>
#include <functional>

#include "../../document.hpp"

class QWidget;

namespace kerfkite {
namespace desktop {
namespace machining {

using Pages = std::function<void(QPagedPaintDevice &)>;

// quote: {"created", "project", "input", "result"} as quote.json holds it.
void print_quote(const Json &quote, QPagedPaintDevice &device);
// Everything that is machined, fitted to one page, or at 1:1 over as many as it takes.
void print_design(const Document &document, const QString &name, bool actual, QPagedPaintDevice &device);
void check_design(const Document &document, bool actual);  // throws what stands in the way of a print

void to_pdf(const QString &file, const QString &title, const Pages &pages);
void to_printer(QWidget *window, const QString &title, const Pages &pages);  // asks which

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite

#endif
