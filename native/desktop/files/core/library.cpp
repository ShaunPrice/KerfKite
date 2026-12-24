#include "library.hpp"

#include <algorithm>
#include <vector>

#include "kerfkite/errors.hpp"
#include "script_text.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

namespace {

constexpr size_t kRevisions = 5;
const char *kUntitled = "Untitled project", *kGone = "This save is no longer in the library.";

std::string word(const Json &object, const char *name) {
    const Json *found = member(object, name);
    return found && found->is_string() ? found->get<std::string>() : std::string();
}

Json good_revisions(const Json &row) {
    Json out = Json::array();
    const Json *kept = member(row, "revisions");
    if (kept && kept->is_array())
        for (const Json &each : *kept)
            if (member(each, "document") && member(each, "document")->is_object()) out.push_back(each);
    return out;
}

}  // namespace

std::string project_name(const Json &document) {
    const Json *metadata = member(document, "metadata");
    const std::string name = metadata ? trimmed(word(*metadata, "name")) : std::string();
    return name.empty() ? kUntitled : first_units(name, 100);
}

std::string project_id(const Json &metadata) {
    const std::string id = first_units(word(metadata, "id"), 100);
    return id == "@draft" ? std::string() : id;
}

Json saved_row(const Json &earlier, Json document, const std::string &id, const std::string &now, bool copy) {
    const std::string name = project_name(document);
    const Json *given = member(document, "metadata");
    Json metadata = given && given->is_object() ? *given : Json::object();
    const std::string created = copy ? std::string() : word(metadata, "created");
    metadata["id"] = id;
    metadata["name"] = copy ? name + " copy" : name;
    metadata["created"] = created.empty() ? now : created;
    metadata["modified"] = now;
    document["metadata"] = std::move(metadata);
    Json revisions = Json::array();
    const Json *last = member(earlier, "document");
    // Saved again as it was: that is no earlier save, and would push out a real one.
    const auto without_dates = [](Json one) {
        const std::string named = project_name(one);
        one["metadata"] = named;
        return one;
    };
    if (last && last->is_object() && without_dates(*last) != without_dates(document)) {
        Json one = Json::object();
        one["saved"] = word(earlier, "saved");
        one["document"] = *last;
        revisions.push_back(std::move(one));
    }
    for (const Json &each : good_revisions(earlier))
        if (revisions.size() < kRevisions) revisions.push_back(each);
    Json row = Json::object();
    row["id"] = id;
    row["document"] = std::move(document);
    row["saved"] = now;
    row["revisions"] = std::move(revisions);
    return row;
}

Json row_summary(const Json &row) {
    const Json *document = member(row, "document");
    Json out = Json::object();
    out["id"] = word(row, "id");
    out["name"] = project_name(document ? *document : Json());
    out["saved"] = word(row, "saved");
    out["revisions"] = Json::array();
    for (const Json &each : good_revisions(row)) out["revisions"].push_back(word(each, "saved"));
    return out;
}

Json listed(const Json &summaries, const std::string &search) {
    std::vector<Json> rows;
    if (summaries.is_array())
        for (const Json &row : summaries)
            if (!word(row, "id").empty() && lower(word(row, "name")).find(lower(search)) != std::string::npos) rows.push_back(row);
    std::stable_sort(rows.begin(), rows.end(), [](const Json &a, const Json &b) { return word(a, "saved") > word(b, "saved"); });
    return Json(rows);
}

Json saved_document(const Json &row, int revision, const std::string &saved) {
    const Json revisions = good_revisions(row);
    if (!row.is_object() || revision >= static_cast<int>(revisions.size())) throw ValueError(kGone);
    const Json &from = revision < 0 ? row : revisions.at(static_cast<size_t>(revision));
    if (revision >= 0 && word(from, "saved") != saved) throw ValueError(kGone);  // another save came between
    const Json *found = member(from, "document");
    if (!found || !found->is_object()) throw ValueError("This save has no readable project document.");
    Json document = *found;
    const Json *metadata = member(document, "metadata");
    if (!metadata || metadata->is_object()) {
        Json whole = metadata ? *metadata : Json::object();
        whole["name"] = project_name(document);
        whole["id"] = word(row, "id");
        document["metadata"] = std::move(whole);
    }
    return document;
}

void check_portable(size_t bytes) {
    if (bytes > 4000000) throw ValueError("Project exceeds the 4 MB portable import limit. Split the artwork into smaller projects before saving.");
}

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite
