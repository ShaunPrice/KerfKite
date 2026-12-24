// The planned cut order of a laser job (laser-order.js): compatible line cuts of one layer are put in an order with
// little travel, inside before outside, and exact copies can be left out. Only the job changes, never the drawing.
#ifndef KERFKITE_DESKTOP_MACHINING_LASER_ORDER_HPP
#define KERFKITE_DESKTOP_MACHINING_LASER_ORDER_HPP

#include <string>
#include <vector>

#include "../../document.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

struct OrderOptions {
    bool enabled = false, nearest = true, inside = true, dedupe = false;
};
struct OrderReport {
    double before = 0, after = 0;  // mm of travel from XY zero
    int removed = 0, skipped = 0, oversize = 0;
};

// `layers` names the output layer of each operation of the job; the job stays as it is when they do not match.
Json plan_order(const Json &job, const std::vector<std::string> &layers, const OrderOptions &options, OrderReport &report);

// The project's own choice (extras.laserOrder).
OrderOptions order_options(const Document &document);
Json order_extra(const OrderOptions &options);
// Plans the document's job as the project asks for; what to tell the operator about it.
std::string plan_request(const Document &document, Json &request);

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite

#endif
