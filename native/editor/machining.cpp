#include "machining.hpp"

#include <kerfkite/cam.hpp>
#include <kerfkite/errors.hpp>
#include <kerfkite/json.hpp>

namespace kerfkite::editor {

std::string Machining::program_text() const {
    std::string out;
    for (const std::string &line : lines) out.append(line).push_back('\n');
    return out;
}

Machining machine(const Value &project) {
    Machining result;
    try {
        // The two JSON types meet as text; numbers are written with every digit a double needs.
        const kerfkite::Job job = kerfkite::generate(kerfkite::Json::parse(project.dump(false)));
        result.lines = job.lines;
        result.warnings = job.warnings;
        result.cut_length = job.cut_length;
        result.cut_minutes = job.cut_minutes;
        result.mode = job.mode;
        result.segments.reserve(job.segments.size());
        for (const kerfkite::Segment &s : job.segments) result.segments.push_back({s.x, s.y, s.nx, s.ny});
        result.ok = true;
    } catch (const kerfkite::NotPorted &e) {
        result.error = std::string("Not available in the native core yet: ") + e.what();
    } catch (const std::exception &e) {
        result.error = e.what();
    }
    return result;
}

}  // namespace kerfkite::editor
