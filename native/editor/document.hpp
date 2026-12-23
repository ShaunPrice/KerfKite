// A KerfKite Studio project (format pi-cnc-studio/1) as the native editor holds it.
//
// A project file carries the editable design (objects, design layers, metadata and other extras) and `settings`,
// the machining project that the core turns into a program. The web editor derives `settings` from the design
// each time it saves; this class derives it the same way, in the same member order, so that both editors save
// the same text for the same design:
//
//   1. The base settings: the editor's form fields, each from the opened project or else as a new page has it
//      (studio/static/app.js editorSettings() and loadFile()).
//   2. One operation for each object that is output, in layer order, with the layer's and then the object's own
//      machining settings over the base (studio/static/design-layers.js assemble()).
//   3. With laser cut-order planning on, the laser operations reordered (studio/static/laser-order.js). That step
//      is not in the native editor yet: such a project is kept as it was saved until its design changes, and then
//      it cannot be machined here (machining_project says so) until the planning is turned off.
//
// Opening checks the file as the web editor does (studio/static/app.js loadFile(), projects.js and the layer
// catalogue). A project that has not been changed is saved exactly as it was read.
#ifndef KERFKITE_EDITOR_DOCUMENT_HPP
#define KERFKITE_EDITOR_DOCUMENT_HPP

#include <array>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "doc_json.hpp"

namespace kerfkite::editor {

struct DocumentError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Layer {
    std::string id, name, color;  // color is #rrggbb
    bool visible = true, output = true;
};

using Point = std::array<double, 2>;
using Path = std::vector<Point>;

class Document {
public:
    static constexpr const char *FORMAT = "pi-cnc-studio/1";
    static constexpr size_t MAX_BYTES = 4000000;

    // A new, empty project: the web editor's form defaults, no objects, named "Untitled project".
    static Document blank();
    // A project read from file text. file_name is used, as the web editor uses it, to name a project whose file
    // has no name. Throws DocumentError with the web editor's message for a file it would refuse.
    static Document open(std::string_view text, std::string_view file_name);

    // The file text: unchanged, the bytes that were read; changed, derived as the web editor saves it.
    std::string save_text() const;
    // The text as derived, whether or not the design changed (the web editor's save of this design).
    std::string derived_text() const;

    bool changed() const { return changed_; }
    void mark_saved();  // the derived text is now the file

    // The machining project for the core. Throws DocumentError when it cannot be made here (see 3. above).
    Value machining_project() const;

    std::string name() const;
    void set_name(std::string_view name);

    size_t object_count() const;
    const Value &object(size_t index) const;
    std::string object_name(size_t index) const;
    std::vector<Path> object_paths(size_t index) const;
    bool object_output(size_t index) const;  // false when the object itself is excluded from output
    std::vector<Layer> layers() const;       // the design layers, cutting order first to last
    size_t layer_of(size_t object) const;     // index into layers()
    std::array<double, 2> work_area() const;  // width and height in millimetres
    std::string mode() const;

    // Edits. Each validates as opening would and leaves the document unchanged when it throws.
    void rename_object(size_t index, std::string_view name);
    void delete_object(size_t index);
    void move_object(size_t index, double dx, double dy);
    void set_layer_visible(std::string_view id, bool visible);
    void set_layer_output(std::string_view id, bool output);

    const Value &root() const { return root_; }

private:
    Document() = default;
    Value derived_root() const;
    Value base_settings() const;
    Value layer_catalog() const;  // design-layers.js catalog(extras.designLayers)
    void check() const;           // the opening checks, on the current design
    void commit(Value objects, Value extras);

    Value root_;           // the file as read, or as last saved
    std::string text_;     // its exact bytes, which an unchanged project is saved as
    Value settings_;       // the saved machining project
    Value objects_;        // array
    Value metadata_;       // as the web editor keeps it after opening
    Value extras_;         // object
    std::string name_;     // the project name field
    bool changed_ = false;
};

}  // namespace kerfkite::editor

#endif
