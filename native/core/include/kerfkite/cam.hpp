// G-code generation without Python: the same programs as studio/cam.py, to the byte.
//
// The Python module remains the reference while the port is in progress. generate() covers the cases
// listed in native/README.md and throws NotPorted, at the point where the reference would enter the
// missing branch, for everything else. It never produces output for a case it does not fully reproduce.
#ifndef KERFKITE_CAM_HPP
#define KERFKITE_CAM_HPP

#include <array>
#include <stdexcept>
#include <string>
#include <vector>

#include "kerfkite/json.hpp"

#include "kerfkite/errors.hpp"  // ValueError

namespace kerfkite {

// A valid request for a feature this library does not yet reproduce. what() names the feature.
struct NotPorted : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// A place where the core answers by a rule of its own, which the Python reference does not share: a repair or a
// reading the format allows where the reference refuses or repairs otherwise, an exact answer where the
// reference's turns on rounding, a limit of the core's own. what names the case. With the reference's rules in
// force (set_reference_rules(true), for a caller that falls back to the Python and for the parity comparison)
// the case is declined: NotPorted(what) is thrown for the reference to answer. Otherwise the core goes on by its
// own rule and notes the case for this thread (take_own_rules).
void own_rule(const char *what);
void set_reference_rules(bool on);
bool reference_rules();
// The cases own_rule noted on this thread since the last call, in order and each once; the call clears them.
std::vector<std::string> take_own_rules();

// One cutting move for the preview: start and end in millimetres, and the laser power when there is one.
struct Segment {
    double x, y, nx, ny, end_z;
    bool has_power;
    double power;
    double start_z;
    bool planar = false;       // a laser move: the heights are the integer 0 in the job data
    bool whole_power = false;  // the power is the integer 0 of a beam-off gap
    bool whole_end = false;    // the end height is the integer 0 that starts a ramp entry
    bool whole_start = false;  // the start height is that integer 0
    bool packed = false;       // a row the reference packs as seven floats for the rotary post (moves and entries)
};

// The drill a drilling job is simulated with.
struct SimulationTool {
    double diameter = 0;
    std::string shape;  // "drill" or "flat"
    double angle = 0;   // the point angle in degrees
};

struct Job {
    std::vector<std::string> lines;
    std::vector<Segment> segments;
    double cut_length = 0, cut_minutes = 0;
    std::string mode;
    std::array<double, 4> bounds{};
    std::vector<std::string> warnings;
    // Of these, the ones about a relief that is cut with another cutter than its depths were worked out for, and whether that
    // cutter would go below the surface. The editors show them by themselves, and ask before such a job is run.
    std::vector<std::string> cutter_warnings;
    bool cuts_too_deep = false;
    // What Studio's job carries beside the program, for its editors and stock simulation. A job of one
    // operation has the paths it cut (after offsets, pockets, fills, the drag knife's corners and holding
    // tabs) and their depths, or none; an ordered job has neither, and says how many operations it has.
    bool prepared = false;
    std::vector<std::vector<std::array<double, 2>>> prepared_paths;
    bool has_prepared_depths = false;  // the depths are a list, not None
    std::vector<std::vector<double>> prepared_depths;
    bool drilled = false;  // drill_holes is in the job: always for drilling, for an ordered job when any hole is
    std::vector<std::array<double, 3>> drill_holes;  // x, y and diameter of each hole
    bool has_simulation_tool = false;
    SimulationTool simulation_tool;
    size_t operations = 0;  // of an ordered job; 0 for a job of one operation
};

// The job for a project, as studio.cam.generate(project) returns it.
Job generate(const Json &project);

// The job as the JSON object the Studio API returns: lines, segments, cut_length, cut_minutes, mode,
// bounds and warnings.
Json to_json(const Job &job);

struct Protocol {
    std::string id, name, family, notes;
    std::vector<std::string> modes;
};

// The controller profile, from the table shared with the editor (studio/static/protocols.json).
const Protocol &get_protocol(const Json *protocol);

// The program as the selected controller family expects it.
std::vector<std::string> postprocess(const std::vector<std::string> &lines, const Json *protocol,
                                     const std::string &mode, const Json *dwell_units);
// The same, taking the lines over: a Grbl program is the lines themselves, and no line is copied.
std::vector<std::string> postprocess(std::vector<std::string> &&lines, const Json *protocol, const std::string &mode,
                                     const Json *dwell_units);

}  // namespace kerfkite

#endif
