#pragma once
#include "plugit/core/scene/PhysicsToAudioRing.h"
#include <cstdint>

namespace plugit::runtime {

// Polls up to 4 Windows XInput controllers (dynamically loading xinput1_4.dll / xinput9_1_0.dll
// with zero extra link dependencies) into lock-free SceneInputStateBank::gamepads[4] (5.122).
class XInputGamepadPoller {
public:
    XInputGamepadPoller() = default;
    ~XInputGamepadPoller();

    XInputGamepadPoller(const XInputGamepadPoller&) = delete;
    XInputGamepadPoller& operator=(const XInputGamepadPoller&) = delete;

    void setEnabled(bool enabled) noexcept { enabled_ = enabled; }
    [[nodiscard]] bool isEnabled() const noexcept { return enabled_; }
    [[nodiscard]] bool isDriverLoaded() const noexcept { return fnGetState_ != nullptr; }

    void pollInto(core::scene::SceneInputStateBank& bank) noexcept;

    // Exposed helper for deterministic unit testing without physical hardware attached.
    static void normalizeRawState(
        uint16_t rawButtons,
        uint8_t leftTrigger,
        uint8_t rightTrigger,
        int16_t thumbLX,
        int16_t thumbLY,
        int16_t thumbRX,
        int16_t thumbRY,
        core::scene::GamepadSnapshot& outSnap) noexcept;

private:
    void ensureLoaded() noexcept;

    bool enabled_ = false;
    bool attemptedLoad_ = false;
    void* dllHandle_ = nullptr;
    void* fnGetState_ = nullptr;
};

} // namespace plugit::runtime
