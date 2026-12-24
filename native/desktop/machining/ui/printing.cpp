#include "printing.hpp"

#include <QBuffer>
#include <QPainter>
#include <QPdfWriter>
#include <QPrintDialog>
#include <QPrinter>
#include <algorithm>
#include <cmath>

#include "../../editor.hpp"
#include "../core/values.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

namespace {

constexpr double kSheetWidth = 277, kSheetHeight = 170;  // of the drawing, beside the margins and the words

const QPageLayout &layout() {
    static const QPageLayout a4(QPageSize(QPageSize::A4), QPageLayout::Landscape, QMarginsF(10, 10, 10, 10), QPageLayout::Millimeter);
    return a4;
}

// A painter whose unit is a millimetre inside the margins.
void begin(QPainter &painter, QPagedPaintDevice &device) {
    if (!painter.begin(&device)) throw ValueError("The print could not be started.");
    painter.scale(device.logicalDpiX() / 25.4, device.logicalDpiY() / 25.4);
}

// Text of a height in millimetres in a box; how high it came.
double write(QPainter &painter, const QRectF &box, const QString &words, double height, int flags = Qt::AlignLeft | Qt::AlignTop, bool bold = false) {
    painter.save();
    QFont font = painter.font();
    font.setPixelSize(100);  // drawn at a hundredth: a font has whole pixels
    font.setBold(bold);
    painter.setFont(font);
    const double scale = height / 100;
    painter.translate(box.topLeft());
    painter.scale(scale, scale);
    QRectF used;
    painter.drawText(QRectF(0, 0, box.width() / scale, box.height() / scale), flags, words, &used);
    painter.restore();
    return used.height() * scale;
}

QString money(double value, const std::string &currency) { return text(currency) + " " + text(fixed(value, 2)); }

size_t sheets(double size, double sheet) { return static_cast<size_t>(std::ceil(size / sheet)); }

const Json &printed(const Json &object) {
    static const Json none = Json::array();
    const Json *output = member(object, "output");
    return output && *output == Json(false) ? none : object.at("paths");
}

}  // namespace

void print_quote(const Json &quote, QPagedPaintDevice &device) {
    QPainter painter;
    begin(painter, device);
    const Json &input = quote.at("input"), &result = quote.at("result");
    const std::string currency = string_of(input, "currency");
    const QString project = text(string_of(quote, "project"));
    const double width = 277;
    double y = write(painter, {0, 0, width, 20}, "Manufacturing quote " + text(string_of(input, "number")), 7, Qt::AlignLeft | Qt::AlignTop, true) + 5;
    if (!string_of(input, "customer").empty()) y += write(painter, {0, y, width, 12}, text(string_of(input, "customer")), 4, Qt::TextWordWrap) + 3;
    y += write(painter, {0, y, width, 12}, project + QString(" \xc2\xb7 ") + text(string_of(quote, "created").substr(0, 10)), 4, Qt::TextWordWrap) + 6;
    const double columns[] = {0, 130, 165, 222, width};
    const auto row = [&](const QStringList &cells, bool bold, bool wide) {
        double high = 0;
        if (wide) {
            high = write(painter, {2, y + 2.5, columns[3] - 4, 20}, cells[0], 4, Qt::TextWordWrap, bold);
            write(painter, {columns[3] + 2, y + 2.5, columns[4] - columns[3] - 4, 20}, cells[1], 4, Qt::AlignLeft, bold);
        } else {
            for (int i = 0; i < 4; ++i)
                high = std::max(high, write(painter, {columns[i] + 2, y + 2.5, columns[i + 1] - columns[i] - 4, 30}, cells[i], 4, Qt::TextWordWrap, bold));
        }
        y += high + 5;
        painter.setPen(QPen(QColor("#ccd4d8"), 0.3));
        painter.drawLine(QPointF(0, y), QPointF(width, y));
        painter.setPen(Qt::black);
    };
    row({"Description", "Quantity", "Unit price ex tax", "Total ex tax"}, true, false);
    row({project, text(number_text(number_of(result, "quantity"))), money(number_of(result, "unitExTax"), currency),
         money(number_of(result, "subtotal"), currency)},
        false, false);
    row({"Tax (" + text(number_text(number_of(input, "tax"))) + "%)", money(number_of(result, "tax"), currency)}, false, true);
    row({"Total", money(number_of(result, "total"), currency)}, true, true);
    y += 6;
    painter.setPen(QColor("#52616b"));
    const QString last =
        "Estimated production quote. Subject to final material, toolpath and setup review. Unit price is rounded; order totals use the unrounded calculation.";
    // Notes that do not fit go on over the pages.
    for (const QString &paragraph : text(string_of(input, "notes")).split('\n')) {
        if (y > 170) {
            device.newPage();
            y = 0;
        }
        y += write(painter, {0, y, width, 190 - y}, paragraph.isEmpty() ? " " : paragraph, 3.8, Qt::TextWordWrap) + 1;
    }
    if (y > 170) {
        device.newPage();
        y = 0;
    }
    write(painter, {0, y + 4, width, 20}, last, 3.4, Qt::TextWordWrap);
}

void check_design(const Document &document, bool actual) {
    const double width = document.number("width"), height = document.number("height");
    if (!(width > 0 && height > 0 && width <= 2000 && height <= 2000)) throw ValueError("Invalid work area");
    bool any = false;
    for (const Json &object : document.objects()) any = any || !printed(object).empty();
    if (!any) throw ValueError("Add artwork to print");
    if (actual && sheets(width, kSheetWidth) * sheets(height, kSheetHeight) > 100) throw ValueError("Print exceeds 100 pages");
}

void print_design(const Document &document, const QString &name, bool actual, QPagedPaintDevice &device) {
    check_design(document, actual);
    const double width = document.number("width"), height = document.number("height");
    const size_t columns = actual ? sheets(width, kSheetWidth) : 1, rows = actual ? sheets(height, kSheetHeight) : 1;
    const double scale = actual ? 1 : std::min(kSheetWidth / width, kSheetHeight / height);
    QPainter painter;
    begin(painter, device);
    painter.setRenderHint(QPainter::Antialiasing);
    for (size_t row = 0; row < rows; ++row)
        for (size_t column = 0; column < columns; ++column) {
            if (row || column) device.newPage();
            write(painter, {0, 0, kSheetWidth, 6},
                  name + QString(" \xc2\xb7 ") + (actual ? "1:1" : "Fit to page") +
                      QString(" \xc2\xb7 row %1/%2, column %3/%4").arg(row + 1).arg(rows).arg(column + 1).arg(columns),
                  3.6);
            painter.save();
            painter.translate(0, 8);
            painter.setClipRect(QRectF(0, 0, actual ? kSheetWidth : width * scale, actual ? kSheetHeight : height * scale));
            painter.scale(scale, scale);
            painter.translate(-kSheetWidth * static_cast<double>(column), -kSheetHeight * static_cast<double>(row));
            painter.setPen(QPen(Qt::black, .15 / scale));
            for (const Json &object : document.objects())
                for (const Json &path : printed(object)) {
                    QPolygonF line;
                    for (const Json &p : path) line << QPointF(p.at(0).get<double>(), height - p.at(1).get<double>());
                    painter.drawPolyline(line);
                }
            painter.restore();
            painter.setPen(QPen(Qt::black, .3));
            const double y = 181;
            painter.drawLine(QPointF(1, y), QPointF(1, y + 3));
            painter.drawLine(QPointF(1, y + 2), QPointF(51, y + 2));
            painter.drawLine(QPointF(51, y), QPointF(51, y + 3));
            write(painter, {15, y + 3, 40, 5}, "50 mm reference", 3);
        }
}

void to_pdf(const QString &file, const QString &title, const Pages &pages) {
    QBuffer made;
    made.open(QIODevice::WriteOnly);
    {
        QPdfWriter writer(&made);
        writer.setTitle(title);
        writer.setCreator("KerfKite");
        writer.setResolution(600);
        writer.setPageLayout(layout());
        pages(writer);
    }
    write_file(file, made.data().toStdString());  // which says so when there is no room for it
}

void to_printer(QWidget *window, const QString &title, const Pages &pages) {
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(title);
    printer.setPageLayout(layout());
    QPrintDialog dialog(&printer, window);
    dialog.setWindowTitle(title);
    if (dialog.exec() == QDialog::Accepted) pages(printer);
}

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
