#include "wizards.hpp"

#include <algorithm>
#include <cmath>

#include "joinery.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

namespace {

double check(double value, const char *label, double low, double high, bool whole = false) {
    if (!(value >= low && value <= high) || (whole && value != std::floor(value)))
        refuse(std::string(label) + " must be " + (whole ? "a whole number " : "") + "between " + plain(low) + " and " + plain(high));
    return value;
}

}  // namespace

// An odd number of fingers along an edge, each as near the wanted width as the length allows.
int fingers(double length, double wanted) {
    const int n = std::max(3, static_cast<int>(std::floor(length / wanted + 0.5)));
    return n % 2 ? n : n + 1;
}

// A rectangle whose edges are fingered. Along a fingered edge the segments alternate; a male edge keeps the even ones
// (so both its ends), a female edge the odd ones. A segment that is not kept is cut back by the thickness. Where two
// edges meet, what either removes is removed, so every corner block of the box belongs to exactly one panel. fit
// widens every slot by that much (below zero it tightens it, to allow for a laser's kerf).
Path panel(double w, double h, double thickness, const std::array<Edge, 4> &edges, double fit) {
    const Point corners[] = {{0, 0}, {w, 0}, {w, h}, {0, h}}, along[] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}}, inward[] = {{0, 1}, {-1, 0}, {0, -1}, {1, 0}};
    const double lengths[] = {w, h, w, h};
    const auto removed = [](const Edge &edge, int k) { return edge.count > 0 && (edge.male ? k % 2 == 1 : k % 2 == 0); };
    Path points;
    for (size_t i = 0; i < 4; ++i) {
        const Edge &edge = edges[i], &before = edges[(i + 3) % 4];
        const Point &c = corners[i], &d = along[i], &n = inward[i], &m = inward[(i + 3) % 4];
        // The corner point, set in along each edge that removes its end segment there.
        const double in_before = removed(before, before.count - 1) ? thickness : 0, in_this = removed(edge, 0) ? thickness : 0;
        points.push_back({c[0] + n[0] * in_this + m[0] * in_before, c[1] + n[1] * in_this + m[1] * in_before});
        if (!edge.count) continue;
        const double step = lengths[i] / edge.count;
        for (int k = 0; k + 1 < edge.count; ++k) {
            const bool here = removed(edge, k), next = removed(edge, k + 1);
            // The boundary moves towards the kept side, so the slot is wider by fit in all.
            const double at = step * (k + 1) + (here ? fit / 2 : -fit / 2);
            for (const bool cut : {here, next}) {
                const double depth = cut ? thickness : 0;
                points.push_back({c[0] + d[0] * at + n[0] * depth, c[1] + d[1] * at + n[1] * depth});
            }
        }
    }
    points.push_back(Point(points.front()));
    return points;
}

// The bottom carries tabs on all four edges; the front and back carry tabs up their sides; the left and right fit
// between them. A lid is made like the bottom.
Box3 box(const BoxRequest &ask) {
    const double thickness = check(ask.thickness, "Material thickness", .5, 50);
    const double width = check(ask.width, "Box width", 3 * thickness, 2000), depth = check(ask.depth, "Box depth", 3 * thickness, 2000),
                 height = check(ask.height, "Box height", 3 * thickness, 2000);
    const double finger = check(ask.finger, "Finger width", thickness, 500), fit = check(ask.fit, "Fit allowance", -1, 1);
    const int nw = fingers(width, finger), nd = fingers(depth, finger), nh = fingers(height, finger);
    const struct {
        double length;
        int count;
        const char *name;
    } sides[] = {{width, nw, "width"}, {depth, nd, "depth"}, {height, nh, "height"}};
    for (const auto &side : sides)
        if (side.length / side.count < thickness + std::fabs(fit) + .2)
            refuse(std::string("The fingers along the ") + side.name + " would be narrower than the material is thick; use a wider finger or a larger box");
    const auto male = [](int count) { return Edge{count, true}; };
    const auto female = [](int count) { return Edge{count, false}; };
    const auto top = [&](int count) { return ask.lid ? female(count) : Edge(); };
    const auto make = [&](const char *name, double w, double h, const std::array<Edge, 4> &edges) {
        return WizardPart{name, {w, h}, panel(w, h, thickness, edges, fit)};
    };
    const std::array<Edge, 4> flat{male(nw), male(nd), male(nw), male(nd)}, front{female(nw), male(nh), top(nw), male(nh)},
        side{female(nd), female(nh), top(nd), female(nh)};
    Box3 out;
    out.parts = {make("Bottom", width, depth, flat), make("Front", width, height, front), make("Back", width, height, front),
                 make("Left side", depth, height, side), make("Right side", depth, height, side)};
    if (ask.lid) out.parts.push_back(make("Lid", width, depth, flat));
    out.fingers = {nw, nd, nh};
    out.inside = {width - 2 * thickness, depth - 2 * thickness, height - (ask.lid ? 2 : 1) * thickness};
    return out;
}

// Strips along the width with slots from the top, and strips along the depth with slots from the bottom: each slot
// is half the height deep.
Dividers dividers(const DividerRequest &ask) {
    const double thickness = check(ask.thickness, "Material thickness", .5, 50), height = check(ask.height, "Divider height", 2, 1000);
    const double width = check(ask.width, "Inside width", 10, 2000), depth = check(ask.depth, "Inside depth", 10, 2000);
    const int columns = static_cast<int>(check(ask.columns, "Compartments across", 1, 40, true)),
              rows = static_cast<int>(check(ask.rows, "Compartments deep", 1, 40, true));
    const double fit = check(ask.fit, "Fit allowance", -1, 1);
    if (columns < 2 && rows < 2) refuse("One compartment needs no dividers");
    const double slot = thickness + fit;
    const auto strip = [&](double length, int count, bool from_top) {
        // The strips stand between equal compartments, so those at the ends are not half a thickness wider.
        const double pitch = (length + thickness) / (count + 1);
        if (count && pitch < slot + 1) refuse("The compartments are too small for this material");
        Path points;
        if (from_top) {
            points = {{0, 0}, {length, 0}, {length, height}};
            for (int i = count; i > 0; --i) {
                const double x = pitch * i - thickness / 2;
                points.insert(points.end(), {{x + slot / 2, height}, {x + slot / 2, height / 2}, {x - slot / 2, height / 2}, {x - slot / 2, height}});
            }
            points.push_back({0, height});
        } else {
            points = {{0, height}, {0, 0}};
            for (int i = 1; i <= count; ++i) {
                const double x = pitch * i - thickness / 2;
                points.insert(points.end(), {{x - slot / 2, 0}, {x - slot / 2, height / 2}, {x + slot / 2, height / 2}, {x + slot / 2, 0}});
            }
            points.push_back({length, 0});
            points.push_back({length, height});
        }
        points.push_back(Point(points.front()));
        return points;
    };
    Dividers out;
    for (int i = 1; i < rows; ++i) out.parts.push_back({"Divider across " + std::to_string(i), {width, height}, strip(width, columns - 1, true)});
    for (int i = 1; i < columns; ++i) out.parts.push_back({"Divider deep " + std::to_string(i), {depth, height}, strip(depth, rows - 1, false)});
    out.compartment = {(width - (columns - 1) * thickness) / columns, (depth - (rows - 1) * thickness) / rows};
    return out;
}

Sign sign(const SignRequest &ask) {
    const double width = check(ask.width, "Sign width", 10, 2000), height = check(ask.height, "Sign height", 10, 2000);
    const double radius = check(ask.radius, "Corner radius", 0, std::min(width, height) / 2), hole = check(ask.hole, "Hole diameter", 0, 50);
    const double inset = check(ask.inset, "Hole inset", hole / 2 + 1, std::min(width / 2, height) - hole / 2 - 1 + 1e-9);
    Sign out;
    if (radius > 0) {
        const int steps = 16;
        const auto corner = [&](double cx, double cy, double start) {
            for (int k = 0; k <= steps; ++k) {
                const double a = start + kPi / 2 * k / steps;
                out.outline.push_back({cx + radius * std::cos(a), cy + radius * std::sin(a)});
            }
        };
        corner(width - radius, radius, -kPi / 2);
        corner(width - radius, height - radius, 0);
        corner(radius, height - radius, kPi / 2);
        corner(radius, radius, kPi);
    } else {
        out.outline = {{0, 0}, {width, 0}, {width, height}, {0, height}};
    }
    out.outline.push_back(Point(out.outline.front()));
    if (hole > 0)
        for (const double x : {inset, width - inset}) {
            Path circle;
            for (int i = 0; i < 49; ++i) circle.push_back({x + hole / 2 * std::cos(i * kPi / 24), height - inset + hole / 2 * std::sin(i * kPi / 24)});
            out.holes.push_back(std::move(circle));
        }
    return out;
}

Change add_project(const Drawing &drawing, const WizardRequest &ask) {
    const Json own = own_settings(drawing.settings);
    const bool router = words(own, "mode") == "router";
    const double given = number(drawing.settings, "tool_diameter"), tool = given != 0 ? given : 3.175;
    // A cutter that goes round the parts takes its own width between two of them, and half of it past the sheet's edge.
    const double margin = router ? std::max(2.0, tool / 2) : 2;
    const double gap = std::max(check(ask.gap, "Gap between parts", 0, 100), router ? tool : 0);
    const double width = number(drawing.settings, "width"), height = number(drawing.settings, "height");
    struct Piece {
        std::string name;
        Paths paths;
        const char *operation;
    };
    std::vector<Piece> pieces;
    Paths holes;  // of a sign: they stay on their blank
    std::string note;
    int relieved = 0, tight = 0;
    const auto add_part = [&](const std::string &name, const Path &path, bool dogbones) {
        DogboneOptions options;
        options.side = "outside";
        Dogbones relief;
        if (dogbones) relief = dogbone(path, tool / 2 + .05, options);
        relieved += relief.corners;
        tight += relief.skipped;
        pieces.push_back({name, {dogbones ? relief.path : path}, "outside"});
    };
    const auto cut_with = [&](double slot, const char *wider) {
        if (router && tool >= slot - 1e-9)
            return " The slots are " + fixed(slot, 2) + " mm wide and will not be cut with a cutter of " + plain(tool) + " mm: use a smaller one.";
        return tight ? " " + std::to_string(tight) + " corners are too tight for a dog-bone with this cutter: use a smaller cutter" + wider + "." : std::string();
    };
    if (ask.kind == "box") {
        const Box3 made = box(ask.box);
        for (const WizardPart &part : made.parts) add_part("Box · " + part.name, part.path, ask.dogbones);
        const double slot = std::min({ask.box.width / made.fingers[0], ask.box.depth / made.fingers[1], ask.box.height / made.fingers[2]}) + ask.box.fit;
        note = "Box added: " + std::to_string(pieces.size()) + " panels, " + std::to_string(made.fingers[0]) + " × " + std::to_string(made.fingers[1]) + " × " +
               std::to_string(made.fingers[2]) + " fingers, inside " + fixed(made.inside[0], 1) + " × " + fixed(made.inside[1], 1) + " × " +
               fixed(made.inside[2], 1) + " mm" + (relieved ? ", " + std::to_string(relieved) + " dog-bones" : "") + "." +
               cut_with(slot, " or wider fingers");
    } else if (ask.kind == "dividers") {
        const Dividers made = dividers(ask.dividers);
        // Two strips only close on each other when the bottoms of their slots are square.
        for (const WizardPart &part : made.parts) add_part(part.name, part.path, router);
        note = std::to_string(pieces.size()) + " dividers added; each compartment is " + fixed(made.compartment[0], 1) + " × " + fixed(made.compartment[1], 1) +
               " mm." + cut_with(ask.dividers.thickness + ask.dividers.fit, "");
    } else {
        Sign made = sign(ask.sign);
        pieces.push_back({"Sign blank", {std::move(made.outline)}, "outside"});
        holes = std::move(made.holes);
        note = "Sign blank added. Cut the holes before the outline.";
    }
    // The parts in rows on the sheet.
    std::vector<Extent> boxes;
    std::vector<Point> sizes;
    for (const Piece &piece : pieces) {
        boxes.push_back(bounds(piece.paths));
        sizes.push_back({boxes.back()[2] - boxes.back()[0], boxes.back()[3] - boxes.back()[1]});
    }
    const Nested placed = nest(sizes, width - 2 * margin, height - 2 * margin, gap);
    std::vector<Point> shifts;
    for (const Place &place : placed.places) shifts.push_back({margin + place.x - boxes[place.index][0], margin + place.y - boxes[place.index][1]});
    if (!holes.empty()) {  // cut before the outline they sit in
        pieces.insert(pieces.begin(), {"Sign hanging holes", std::move(holes), "inside"});
        shifts.insert(shifts.begin(), Point(shifts.front()));
    }
    Change out{drawing.objects, -1, "", note, Json::object()};
    for (size_t i = 0; i < pieces.size(); ++i) {
        for (Path &path : pieces[i].paths)
            for (Point &p : path) p = {p[0] + shifts[i][0], p[1] + shifts[i][1]};
        Json object = Json::object();
        object["designLayerId"] = drawing.layer;
        object["name"] = pieces[i].name;
        object["paths"] = json_of(pieces[i].paths);
        if (router) {  // a router follows the outline at the cutter's radius; a laser or knife follows the line itself
            object["operationSettings"] = own;
            object["operationSettings"]["operation"] = pieces[i].operation;
        }
        out.objects.push_back(std::move(object));
    }
    out.selected = static_cast<int>(out.objects.size()) - 1;
    out.message = note + (router ? " Each part has an outside profile; set the depth to the material thickness and add holding tabs." : " Generate a preview.");
    return out;
}

namespace {

BoxRequest box_of(const Json &raw) {
    BoxRequest ask;
    ask.thickness = number(raw, "thickness", NAN);
    ask.width = number(raw, "width", NAN);
    ask.depth = number(raw, "depth", NAN);
    ask.height = number(raw, "height", NAN);
    ask.finger = number(raw, "finger", 3 * ask.thickness);
    ask.fit = number(raw, "fit", 0);
    ask.lid = yes(raw, "lid");
    return ask;
}

DividerRequest dividers_of(const Json &raw) {
    return {number(raw, "width", NAN),   number(raw, "depth", NAN), number(raw, "height", NAN), number(raw, "thickness", NAN),
            number(raw, "columns", NAN), number(raw, "rows", NAN),  number(raw, "fit", 0)};
}

SignRequest sign_of(const Json &raw) {
    SignRequest ask;
    ask.width = number(raw, "width", NAN);
    ask.height = number(raw, "height", NAN);
    ask.radius = number(raw, "radius", 0);
    ask.hole = number(raw, "hole", 0);
    ask.inset = number(raw, "inset", std::max(10.0, ask.hole * 2));
    return ask;
}

Json json_of(const std::vector<WizardPart> &parts) {
    Json out = Json::array();
    for (const WizardPart &part : parts) out.push_back(Json{{"name", part.name}, {"size", Json(part.size)}, {"path", surfaces::json_of(part.path)}});
    return out;
}

}  // namespace

void add_wizard_functions(Functions &made) {
    made["wizards.fingers"] = [](const Json &with) { return Json(fingers(with.at(0).get<double>(), with.at(1).get<double>())); };
    made["wizards.panel"] = [](const Json &with) {
        std::array<Edge, 4> edges;
        for (size_t i = 0; i < 4; ++i)
            if (const Json &edge = with.at(3).at(i); edge.is_object()) edges[i] = {static_cast<int>(number(edge, "count")), yes(edge, "male")};
        return surfaces::json_of(
            panel(with.at(0).get<double>(), with.at(1).get<double>(), with.at(2).get<double>(), edges, with.size() > 4 ? with.at(4).get<double>() : 0));
    };
    made["wizards.box"] = [](const Json &with) {
        const Box3 out = box(box_of(with.at(0)));
        return Json{{"parts", json_of(out.parts)},
                    {"fingers", Json{{"width", out.fingers[0]}, {"depth", out.fingers[1]}, {"height", out.fingers[2]}}},
                    {"inside", Json(out.inside)}};
    };
    made["wizards.dividers"] = [](const Json &with) {
        const Dividers out = dividers(dividers_of(with.at(0)));
        return Json{{"parts", json_of(out.parts)}, {"compartment", Json(out.compartment)}};
    };
    made["wizards.sign"] = [](const Json &with) {
        const Sign out = sign(sign_of(with.at(0)));
        return Json{{"outline", surfaces::json_of(out.outline)}, {"holes", surfaces::json_of(out.holes)}};
    };
    made["wizards.add"] = [](const Json &with) {
        const Json &f = with.at(1);
        const auto at = [&f](const char *name) { return number(f, name, NAN); };
        WizardRequest ask;
        ask.kind = words(f, "wizardKind");
        ask.gap = at("wizardGap");
        ask.box = {at("boxWidth"), at("boxDepth"), at("boxHeight"), at("boxThickness"), at("boxFinger"), at("boxFit"), yes(f, "boxLid")};
        ask.dogbones = yes(f, "boxDogbones");
        ask.dividers = {at("dividerWidth"),   at("dividerDepth"), at("dividerHeight"), at("dividerThickness"),
                        at("dividerColumns"), at("dividerRows"),  at("dividerFit")};
        ask.sign = {at("signWidth"), at("signHeight"), at("signRadius"), at("signHole"), at("signInset")};
        return surfaces::json_of(add_project(drawing_of(with.at(0)), ask));
    };
}

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite
