// A sketch being edited (studio/static/solid-sketch.js): one closed loop of points with fillets, cubic edges and
// relations. Edits stay here until they are applied. What needs the solver is a Trial: its request goes to
// /api/solid-cad/sketch-points, and take() has the answer.
#ifndef KERFKITE_DESKTOP_SOLID_SKETCH_HPP
#define KERFKITE_DESKTOP_SOLID_SKETCH_HPP

#include "values.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

constexpr int kNew = -1;  // in a new order of points: one that was not there

// The relations or curves after the points were put in another order; throws when one of them would lose its edge.
Json remap_relations(const Json &relations, size_t count, const std::vector<int> &indices);
Json remap_curves(const Json &curves, const std::vector<int> &indices, bool trim);

// A place on the sketch plane as it is written down: on the grid when it snaps.
P2 snapped(P2 at, double step, bool snap);

struct Crossing {
    bool found = false;
    P2 at{};
    std::vector<size_t> edges;  // the ends of the first line, then of the second
    std::vector<int> kept;      // the points of the retained loop, after the crossing
};

struct Trial {
    enum class Kind { Look, Fillet, Curve, Relations } kind = Kind::Look;
    Json request;
    int active = -1;           // the point it was asked for
    Json fillets, curves, constraints;
    std::string action;  // of Relations: add, replace, remove
    size_t at = 0;
};

class Sketch {
public:
    Sketch(const Json &feature, const Json &parameters);

    // The answer to the first request, solve(false), before anything else; tells of relations that cannot be met.
    std::string begin(const Json &report);
    Trial solve(bool validate = false) const;
    // What the answer changes, and what to tell of it; throws a refusal of a relation. `selected` is the relation to
    // show as chosen afterwards.
    std::string take(const Trial &trial, const Json &report);
    Json result() const;  // {points, fillets, curves, parameters, constraints}

    size_t size() const { return coords.size(); }
    bool revolved() const { return revolved_; }
    const char *axis(int which) const { return which ? (revolved_ ? "Z" : "Y") : (revolved_ ? "Radius" : "X"); }

    // Each returns what to tell, and throws what stands in the way.
    std::string insert(P2 at);  // after the active point
    std::string remove();
    std::string drag_point(P2 to);
    std::string drag_handle(size_t side, P2 to);
    std::string link(int axis, const std::string &parameter);
    std::string release(int axis);
    std::string align(int axis);  // the active edge: 1 horizontal, 0 vertical
    Trial fillet(const std::string &radius) const;
    std::string sharpen();
    Trial curve(const std::array<std::array<std::string, 2>, 2> &controls, bool tangent_start, bool tangent_end) const;
    std::string straighten();
    Crossing crossing(size_t first, size_t second, bool around) const;
    std::string trim(size_t first, size_t second, bool around);
    // action: add, replace or remove; `at` the chosen relation. value and fixed_y as typed.
    Trial relation(const std::string &action, size_t at, const std::string &kind, size_t a, size_t b, const std::string &value, const std::string &fixed_y) const;

    // The fields' first values.
    std::array<std::string, 2> relation_defaults(const std::string &kind, size_t a, size_t b) const;
    std::array<std::array<std::string, 2>, 2> curve_defaults() const;
    std::string relation_label(size_t index) const;
    std::string freedom() const;   // degrees of freedom, or why there are none to tell
    std::string position() const;  // of the active point
    bool has_curve(size_t index) const { return index < curves.size() && !curves.at(index).is_null(); }
    bool has_fillet(size_t index) const;

    Json points, fillets, constraints, curves, parameters;
    std::vector<P2> coords;  // where the points are now
    Json handles, outline;   // null when there are none
    int active = -1;
    bool waiting = false;  // for the solver: ask solve()
    unsigned long long revision = 0;

private:
    Json request(bool validate, const Json &relations, const Json &edges, const Json &radii) const;
    void changed();
    void read(const Json &report);
    std::vector<int> order() const;

    bool revolved_;
    std::string kind_;
    Json resolved_;                 // the parameters' values
    Json diagnosis_ = Json();       // {dof, redundant}, or null
    std::string conflict_;          // the relations cannot be met
};

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite

#endif
