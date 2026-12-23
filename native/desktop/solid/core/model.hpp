// The solid model of a project (the extras' solidCAD): named parameters and an ordered list of features, as
// studio/static/solid-cad.js keeps them. Nothing here builds geometry: that is /api/solid-cad's.
#ifndef KERFKITE_DESKTOP_SOLID_MODEL_HPP
#define KERFKITE_DESKTOP_SOLID_MODEL_HPP

#include "values.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

constexpr size_t kMostFeatures = 64;

Json empty_model();
Json lesson_model();
Json read_model(const Json *saved);  // the model of a project, or an empty one; throws for one of another format
bool parameter_name_free(const Json &model, const std::string &name);
Json new_feature(const std::string &kind, const Json &features);
Json new_pattern(const std::string &kind);
// The model with a scripted feature's new source, or with a new one when `id` is null. `at` is the feature's place.
struct Proposed {
    Json model;
    size_t at;
};
Proposed with_script(const Json &model, const std::string &source, const Json &id, const std::string &name, const Json *overrides);
Proposed with_step(const Json &model, const std::string &content);
Proposed with_feature(const Json &model, Json feature);  // given an id when it has none, or one already taken

// A sketched feature's points: the curves, fillets and relations follow, or the change is refused.
void remove_point(Json &feature, size_t index);
void add_point(Json &feature);

// Where the part goes on the bed, its lower left at x and y; throws when it does not fit.
void check_placement(const Json &mesh, double x, double y, Bed bed, double slack, const char *refusal);
int lesson_step(int step, const Json &model, const Json &mesh);

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite

#endif
