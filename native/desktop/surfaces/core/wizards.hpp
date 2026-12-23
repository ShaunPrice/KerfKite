// Standard projects drawn from a few dimensions: studio/static/project-wizards.js.
#ifndef KERFKITE_DESKTOP_SURFACES_WIZARDS_HPP
#define KERFKITE_DESKTOP_SURFACES_WIZARDS_HPP

#include "common.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

struct Edge {
    int count = 0;  // 0: straight
    bool male = false;
};
Path panel(double w, double h, double thickness, const std::array<Edge, 4> &edges, double fit = 0);  // bottom, right, top, left
int fingers(double length, double wanted);

struct WizardPart {
    std::string name;
    Point size;
    Path path;
};
struct BoxRequest {
    double width = 120, depth = 80, height = 60, thickness = 6, finger = 18, fit = 0;
    bool lid = false;
};
struct Box3 {
    std::vector<WizardPart> parts;
    std::array<int, 3> fingers;    // across, deep and high
    std::array<double, 3> inside;
};
Box3 box(const BoxRequest &request);

struct DividerRequest {
    double width = 200, depth = 150, height = 40, thickness = 3, columns = 3, rows = 2, fit = 0;
};
struct Dividers {
    std::vector<WizardPart> parts;
    Point compartment;
};
Dividers dividers(const DividerRequest &request);

struct SignRequest {
    double width = 200, height = 100, radius = 10, hole = 5, inset = 12;
};
struct Sign {
    Path outline;
    Paths holes;
};
Sign sign(const SignRequest &request);

struct WizardRequest {
    std::string kind = "box";  // "box", "dividers" or "sign"
    BoxRequest box;
    bool dogbones = true;
    DividerRequest dividers;
    SignRequest sign;
    double gap = 6;
};
Change add_project(const Drawing &drawing, const WizardRequest &request);

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite

#endif
