// The project's assembly (the extras' assembly): parts, their mates and additional mates, as
// studio/static/assembly.js edits them. /api/assembly/solve places the parts.
#ifndef KERFKITE_DESKTOP_SOLID_ASSEMBLY_HPP
#define KERFKITE_DESKTOP_SOLID_ASSEMBLY_HPP

#include "values.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

constexpr size_t kMostParts = 24, kMostMates = 48;

Json read_assembly(const Json *saved);  // {version, parts, mates[, constraints]}; throws for one it does not know
Json read_vector(const std::string &text);  // three numbers with commas or spaces between them
std::string vector_text(const Json *values);  // 0, 0, 0 when there are none

const Json *part_of(const Json &assembly, const std::string &id);
const Json *mate_of(const Json &assembly, const std::string &child);

// What the fields say of a part. Without a parent it stands on its own at origin and rotation.
struct Placement {
    std::string parent, kind;
    std::string origin, rotation;
    std::string parent_origin, parent_rotation, child_origin, child_rotation, offset, turn;
};
void set_placement(Json &assembly, const std::string &part, const Placement &fields);

std::string add_part(Json &assembly, const Json &model);  // its name
void rename_part(Json &assembly, const std::string &part, const std::string &name);
void replace_geometry(Json &assembly, const std::string &part, const Json &model);
void remove_part(Json &assembly, const std::string &part);
struct Relation {
    std::string other, kind, other_origin, other_rotation, own_origin, own_rotation;
};
void add_relation(Json &assembly, const std::string &part, const Relation &fields);
void remove_relation(Json &assembly, size_t index);

const char *freedom_of(const std::string &kind);
std::string report_of(const Json &solved);

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite

#endif
