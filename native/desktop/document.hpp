// A KerfKite project as the desktop editor holds it: the drawing, its settings and everything else the file
// carried. No Qt here, so that the self-test needs none.
//
// The file is the web editor's own (pi-cnc-studio/1). What this editor does not know it keeps as it was, and
// limits() names what it would leave out of a job, so that a project is never machined as something it is not.
#ifndef KERFKITE_DESKTOP_DOCUMENT_HPP
#define KERFKITE_DESKTOP_DOCUMENT_HPP

#include <array>
#include <string>
#include <vector>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {

using Box = std::array<double, 4>;  // left, bottom, right, top

class Document {
public:
    Document();

    // Replaces the document; throws ValueError and changes nothing when the text is no project.
    void load(const std::string &text);
    std::string save() const;
    void clear();

    const Json &objects() const { return state_.objects; }
    const Json &settings() const { return state_.settings; }
    Json setting(const std::string &name) const;
    double number(const std::string &name) const;
    void set(const std::string &name, Json value);

    std::string name() const;
    std::string color(size_t index) const;  // of the object's layer
    bool visible(size_t index) const;
    bool output(size_t index) const;  // the object and its layer both go to the machine
    Box bounds(size_t index) const;
    // The object at a point: the smallest whose outline or inside is within `reach` of it, or -1.
    int at(double x, double y, double reach) const;

    size_t add_rectangle(double x, double y, double width, double height);
    size_t add_ellipse(double x, double y, double width, double height);
    size_t add_polygon(double x, double y, double size, int sides);
    void remove(size_t index);
    void move(size_t index, double dx, double dy);
    void place(size_t index, const Box &box);
    void set_output(size_t index, bool on);
    void reorder(size_t index, int by);

    bool can_undo() const { return !past_.empty(); }
    bool can_redo() const { return !future_.empty(); }
    void undo();
    void redo();
    // Counts every change: a preview belongs to the count it was made at.
    unsigned long long revision() const { return revision_; }
    bool modified() const { return revision_ != saved_; }
    void mark_saved() { saved_ = revision_; }

    // The job request for this drawing, as the web editor's project() makes it: layer by layer, each object with
    // its layer's settings and its own over the general ones.
    Json project() const;
    // What of this project the job request leaves out, in the operator's words; empty when nothing.
    std::vector<std::string> limits() const;

private:
    struct State {
        Json objects, settings, extras;
    };
    Json layers() const;
    const Json &layer_of(const Json &object, const Json &rows) const;
    void changing();
    size_t add(const char *name, Json path);
    Json &path_object(size_t index);

    State state_;
    Json rest_;  // the file's other members
    std::vector<State> past_, future_;
    unsigned long long revision_ = 1, saved_ = 1;
};

}  // namespace desktop
}  // namespace kerfkite

#endif
