#include "functions.hpp"

#include "document.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

// A project opened and saved again.
Json save(const Json &arguments) {
    if (!arguments.is_array() || arguments.empty()) throw ValueError("Give a project.");
    Document document;
    document.load(arguments.at(0).dump());
    return document.content();
}

}  // namespace

const Functions &functions() {
    static const Functions all = [] {
        Functions made;
        made["document.save"] = save;
        add_drawing_functions(made);
        add_artwork_functions(made);
        add_files_functions(made);
        add_machining_functions(made);
        add_surfaces_functions(made);
        add_solid_functions(made);
        add_machine_functions(made);
        add_workbench_functions(made);
        return made;
    }();
    return all;
}

}  // namespace desktop
}  // namespace kerfkite
