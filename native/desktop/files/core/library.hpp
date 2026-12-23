// The library of saved projects on this computer: studio/static/projects.js. A saved project is one row,
// {"id", "document", "saved", "revisions": [{"saved", "document"}, ...]}, with up to five earlier saves.
#ifndef KERFKITE_DESKTOP_FILES_LIBRARY_HPP
#define KERFKITE_DESKTOP_FILES_LIBRARY_HPP

#include <string>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

std::string project_name(const Json &document);  // "Untitled project" when it has none
std::string project_id(const Json &metadata);     // empty when it has none a library can use
// The row after a save. `earlier` is the row the library holds for `id`, or null; `now` as 2026-12-24T09:30:00.000Z.
// The row's document carries the metadata the open project takes over.
Json saved_row(const Json &earlier, Json document, const std::string &id, const std::string &now, bool copy);
Json row_summary(const Json &row);                                 // {"id", "name", "saved", "revisions": [times]}
Json listed(const Json &summaries, const std::string &search);      // those whose name holds the text, the latest first
// The document of a save, or of an earlier one from 0; it gets the name and id it lacks. ValueError when it is gone.
Json saved_document(const Json &row, int revision, const std::string &saved);
void check_portable(size_t bytes);  // a project file holds up to 4 MB

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite

#endif
