// The core's program for a machining project, called in the editor's own process: no server and no HTTP.
#ifndef KERFKITE_EDITOR_MACHINING_HPP
#define KERFKITE_EDITOR_MACHINING_HPP

#include <string>
#include <vector>

#include "canvas.hpp"
#include "doc_json.hpp"

namespace kerfkite::editor {

struct Machining {
    bool ok = false;
    std::string error;                     // the core's message when it refused the project
    std::vector<std::string> lines;        // the program, as Studio's Generate makes it
    std::vector<PreviewSegment> segments;  // the cutting moves, for the preview
    std::vector<std::string> warnings;
    double cut_length = 0, cut_minutes = 0;
    std::string mode;

    // The program file as Studio exports it: the lines, each ended by a newline.
    std::string program_text() const;
};

Machining machine(const Value &project);

}  // namespace kerfkite::editor

#endif
