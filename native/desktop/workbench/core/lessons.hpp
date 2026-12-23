// The machining lessons (machining-lessons.js): a toolpath with one setting to put right, a corner to trim and a
// loft to cut across. No Qt here.
#ifndef KERFKITE_DESKTOP_WORKBENCH_LESSONS_HPP
#define KERFKITE_DESKTOP_WORKBENCH_LESSONS_HPP

#include <string>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace workbench {

struct Lesson {
    const char *mode, *head, *title, *task, *label;
    double initial, low, high, step, target;
};
extern const Lesson kLessons[3];  // router, laser, knife

Json lesson_project(const Lesson &lesson, double setting);  // for /api/generate
std::string lesson_feedback(const Lesson &lesson, double setting);
std::string lesson_metrics(const Json &result, double percent);  // of the playback
// The arms kept of two crossing lines ("left" or "right", "upper" or "lower"; empty: not chosen yet): {"path",
// "feedback"}, with no path until both are chosen. Its Y runs down the picture, which is 80 x 50.
Json trim_lesson(const std::string &horizontal, const std::string &vertical);
// The duct from a 40 x 24 mm base to a round outlet 20 mm above it, cut at a height: {"valid", "size", "feedback",
// "outline", "centre", "radius", "offset"}.
Json loft_lesson(double diameter, double offset, double z);

}  // namespace workbench
}  // namespace desktop
}  // namespace kerfkite

#endif
