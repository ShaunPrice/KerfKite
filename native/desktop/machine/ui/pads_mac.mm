// Gamepads on macOS, by the system's GameController framework, which knows the layout of each make. Built with ARC.
#import <GameController/GameController.h>

#include "pads.hpp"

namespace kerfkite {
namespace desktop {

namespace {

class GameControllers : public PadReader {
public:
    std::vector<Name> list() override {
        std::vector<Name> out;
        for (GCController *pad in GCController.controllers) {
            if (!pad.extendedGamepad) continue;
            NSString *name = pad.vendorName ?: @"Gamepad";
            out.push_back({key(pad), name.UTF8String});
        }
        return out;
    }

    std::optional<machine::PadState> read(const std::string &id) override {
        for (GCController *pad in GCController.controllers) {
            GCExtendedGamepad *now = pad.extendedGamepad;
            if (!now || key(pad) != id) continue;
            machine::PadState out;
            out.axes = {now.leftThumbstick.xAxis.value, -now.leftThumbstick.yAxis.value, now.rightThumbstick.xAxis.value, -now.rightThumbstick.yAxis.value};  // Y is up here
            out.buttons[0] = now.buttonA.pressed;
            out.buttons[machine::kPadStop] = now.buttonB.pressed;
            out.buttons[4] = now.leftShoulder.pressed;
            out.buttons[5] = now.rightShoulder.pressed;
            out.buttons[machine::kPadHold] = now.buttonMenu.pressed;
            return out;
        }
        return std::nullopt;
    }

private:
    // A pad keeps its number while it is connected, and no other gets it: known_ holds each object that was seen.
    std::string key(GCController *pad) {
        NSUInteger at = [known_ indexOfObjectIdenticalTo:pad];
        if (at == NSNotFound) {
            at = known_.count;
            [known_ addObject:pad];
        }
        return std::to_string(at);
    }

    NSMutableArray<GCController *> *known_ = [NSMutableArray array];
};

}  // namespace

std::unique_ptr<PadReader> system_pads() { return std::make_unique<GameControllers>(); }

}  // namespace desktop
}  // namespace kerfkite
