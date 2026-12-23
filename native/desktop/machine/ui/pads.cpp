#include "pads.hpp"

#include <algorithm>
#include <cmath>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <xinput.h>
#elif defined(__linux__)
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <array>
#endif

namespace kerfkite {
namespace desktop {

#ifdef _WIN32

namespace {

// XInput is part of Windows, under a name that depends on its age; without it there are no gamepads.
class XInput : public PadReader {
public:
    XInput() {
        for (const wchar_t *name : {L"xinput1_4.dll", L"xinput9_1_0.dll"}) {
            library_ = LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (library_) get_state_ = reinterpret_cast<GetState>(reinterpret_cast<void *>(GetProcAddress(library_, "XInputGetState")));
            if (get_state_) return;
            if (library_) FreeLibrary(library_);
            library_ = nullptr;
        }
    }
    ~XInput() override {
        if (library_) FreeLibrary(library_);
    }
    XInput(const XInput &) = delete;
    XInput &operator=(const XInput &) = delete;

    std::vector<Name> list() override {
        std::vector<Name> out;
        for (int i = 0; i < static_cast<int>(XUSER_MAX_COUNT); ++i)
            if (read(std::to_string(i))) out.push_back({std::to_string(i), "Gamepad " + std::to_string(i + 1)});
        return out;
    }

    std::optional<machine::PadState> read(const std::string &id) override {
        XINPUT_STATE state = {};
        if (!get_state_ || id.size() != 1 || get_state_(static_cast<DWORD>(id[0] - '0'), &state) != ERROR_SUCCESS) return std::nullopt;
        const XINPUT_GAMEPAD &pad = state.Gamepad;
        const auto share = [](SHORT value) { return std::max(-1.0, value / 32767.0); };
        const auto down = [&](int button) { return (pad.wButtons & button) != 0; };
        machine::PadState out;
        out.axes = {share(pad.sThumbLX), -share(pad.sThumbLY), share(pad.sThumbRX), -share(pad.sThumbRY)};  // XInput's Y is up
        out.buttons[0] = down(XINPUT_GAMEPAD_A);
        out.buttons[machine::kPadStop] = down(XINPUT_GAMEPAD_B);
        out.buttons[4] = down(XINPUT_GAMEPAD_LEFT_SHOULDER);
        out.buttons[5] = down(XINPUT_GAMEPAD_RIGHT_SHOULDER);
        out.buttons[machine::kPadHold] = down(XINPUT_GAMEPAD_START);
        return out;
    }

private:
    using GetState = DWORD(WINAPI *)(DWORD, XINPUT_STATE *);
    HMODULE library_ = nullptr;
    GetState get_state_ = nullptr;
};

}  // namespace

std::unique_ptr<PadReader> system_pads() { return std::make_unique<XInput>(); }

#elif defined(__linux__)

namespace {

constexpr int kAxes[] = {ABS_X, ABS_Y, ABS_RX, ABS_RY};
constexpr size_t kLong = 8 * sizeof(unsigned long);
template <int count> using Bits = std::array<unsigned long, static_cast<size_t>(count) / kLong + 1>;
template <class Set> bool has(const Set &bits, int bit) { return bits[static_cast<size_t>(bit) / kLong] >> (static_cast<size_t>(bit) % kLong) & 1; }

// The state is asked of the kernel at each look, so there is no queue of events to fall behind on or to lose one from.
class Evdev : public PadReader {
public:
    ~Evdev() override { leave(); }

    std::vector<Name> list() override {
        std::vector<Name> out;
        DIR *folder = opendir("/dev/input");
        if (!folder) return out;
        while (const dirent *entry = readdir(folder)) {
            const std::string name = entry->d_name;
            if (name.compare(0, 5, "event") != 0) continue;
            const std::string path = "/dev/input/" + name;
            const int file = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (file < 0) continue;  // another device, which is not ours to read
            char label[128] = "";
            if (standard(file)) out.push_back({path, ioctl(file, EVIOCGNAME(sizeof label - 1), label) > 0 && *label ? std::string(label) : "Gamepad"});
            close(file);
        }
        closedir(folder);
        std::sort(out.begin(), out.end(), [](const Name &a, const Name &b) { return a.id < b.id; });
        return out;
    }

    // The device stays open from the first look: another one that takes its place under the same name is not it.
    std::optional<machine::PadState> read(const std::string &id) override {
        if (id != id_) {
            leave();
            file_ = open(id.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (file_ >= 0 && !standard(file_)) leave();
            if (file_ < 0) return std::nullopt;
            id_ = id;
        }
        machine::PadState out;
        Bits<KEY_MAX> keys{};
        if (ioctl(file_, EVIOCGKEY(sizeof keys), keys.data()) < 0) return leave(), std::nullopt;
        for (size_t i = 0; i < out.axes.size(); ++i) {
            input_absinfo axis = {};
            if (ioctl(file_, EVIOCGABS(kAxes[i]), &axis) < 0) return leave(), std::nullopt;
            const double range = static_cast<double>(axis.maximum) - axis.minimum;
            out.axes[i] = range > 0 ? 2 * (static_cast<double>(axis.value) - axis.minimum) / range - 1 : NAN;
        }
        out.buttons[0] = has(keys, BTN_SOUTH);
        out.buttons[machine::kPadStop] = has(keys, BTN_EAST);
        out.buttons[4] = has(keys, BTN_TL);
        out.buttons[5] = has(keys, BTN_TR);
        out.buttons[machine::kPadHold] = has(keys, BTN_START);
        return out;
    }

private:
    // By the kernel's rules for gamepads (Documentation/input/gamepad.rst). A pad no driver knows reports its buttons in
    // the order it was wired, with BTN_C and BTN_Z among them: which is which cannot be told, so it is left out.
    static bool standard(int file) {
        Bits<KEY_MAX> keys{};
        Bits<ABS_MAX> axes{};
        if (ioctl(file, EVIOCGBIT(EV_KEY, sizeof keys), keys.data()) < 0 || ioctl(file, EVIOCGBIT(EV_ABS, sizeof axes), axes.data()) < 0) return false;
        for (const int button : {BTN_SOUTH, BTN_EAST, BTN_TL, BTN_TR, BTN_START})
            if (!has(keys, button)) return false;
        for (const int axis : kAxes)
            if (!has(axes, axis)) return false;
        return !has(keys, BTN_C) && !has(keys, BTN_Z);
    }
    void leave() {
        if (file_ >= 0) close(file_);
        file_ = -1;
        id_.clear();
    }

    int file_ = -1;
    std::string id_;
};

}  // namespace

std::unique_ptr<PadReader> system_pads() { return std::make_unique<Evdev>(); }

#elif !defined(__APPLE__)  // there it is pads_mac.mm

std::unique_ptr<PadReader> system_pads() { return nullptr; }

#endif

}  // namespace desktop
}  // namespace kerfkite
