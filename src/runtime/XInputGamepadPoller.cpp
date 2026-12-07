#include "plugit/runtime/XInputGamepadPoller.h"
#include <algorithm>
#include <cmath>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {
struct XInputGamepadRaw {
    uint16_t wButtons;
    uint8_t bLeftTrigger;
    uint8_t bRightTrigger;
    int16_t sThumbLX;
    int16_t sThumbLY;
    int16_t sThumbRX;
    int16_t sThumbRY;
};
struct XInputStateRaw {
    uint32_t dwPacketNumber;
    XInputGamepadRaw Gamepad;
};
using XInputGetStateFn = uint32_t(__stdcall*)(uint32_t dwUserIndex, XInputStateRaw* pState);
} // namespace
#endif

namespace plugit::runtime {

namespace {
inline float normalizeThumbAxis(int16_t v, int16_t deadzone) noexcept
{
    const float fv = static_cast<float>(v);
    const float dz = static_cast<float>(deadzone);
    if (std::abs(fv) <= dz) return 0.0f;
    const float sign = (fv >= 0.0f) ? 1.0f : -1.0f;
    const float mag = std::min(1.0f, (std::abs(fv) - dz) / (32767.0f - dz));
    return sign * mag;
}
} // namespace

XInputGamepadPoller::~XInputGamepadPoller()
{
#ifdef _WIN32
    if (dllHandle_ != nullptr) {
        FreeLibrary(static_cast<HMODULE>(dllHandle_));
        dllHandle_ = nullptr;
        fnGetState_ = nullptr;
    }
#endif
}

void XInputGamepadPoller::ensureLoaded() noexcept
{
    if (attemptedLoad_) return;
    attemptedLoad_ = true;
#ifdef _WIN32
    HMODULE mod = LoadLibraryA("xinput1_4.dll");
    if (mod == nullptr) mod = LoadLibraryA("xinput9_1_0.dll");
    if (mod == nullptr) mod = LoadLibraryA("xinput1_3.dll");
    if (mod != nullptr) {
        auto* fn = reinterpret_cast<void*>(GetProcAddress(mod, "XInputGetState"));
        if (fn != nullptr) {
            dllHandle_ = static_cast<void*>(mod);
            fnGetState_ = fn;
        } else {
            FreeLibrary(mod);
        }
    }
#endif
}

void XInputGamepadPoller::normalizeRawState(
    uint16_t rawButtons,
    uint8_t leftTrigger,
    uint8_t rightTrigger,
    int16_t thumbLX,
    int16_t thumbLY,
    int16_t thumbRX,
    int16_t thumbRY,
    core::scene::GamepadSnapshot& outSnap) noexcept
{
    outSnap.connected = true;
    outSnap.leftX = normalizeThumbAxis(thumbLX, 7849);
    outSnap.leftY = normalizeThumbAxis(thumbLY, 7849);
    outSnap.rightX = normalizeThumbAxis(thumbRX, 8689);
    outSnap.rightY = normalizeThumbAxis(thumbRY, 8689);
    outSnap.leftTrigger = (leftTrigger > 30) ? (static_cast<float>(leftTrigger - 30) / 225.0f) : 0.0f;
    outSnap.rightTrigger = (rightTrigger > 30) ? (static_cast<float>(rightTrigger - 30) / 225.0f) : 0.0f;

    // Canonical bitmask layout: bit 0=A, 1=B, 2=X, 3=Y, 4=LB, 5=RB, 6=Back, 7=Start, 8=LS, 9=RS, 10..13=DPad U/D/L/R
    uint32_t mask = 0u;
    if (rawButtons & 0x1000u) mask |= (1u << 0);  // A
    if (rawButtons & 0x2000u) mask |= (1u << 1);  // B
    if (rawButtons & 0x4000u) mask |= (1u << 2);  // X
    if (rawButtons & 0x8000u) mask |= (1u << 3);  // Y
    if (rawButtons & 0x0100u) mask |= (1u << 4);  // LB
    if (rawButtons & 0x0200u) mask |= (1u << 5);  // RB
    if (rawButtons & 0x0020u) mask |= (1u << 6);  // Back
    if (rawButtons & 0x0010u) mask |= (1u << 7);  // Start
    if (rawButtons & 0x0040u) mask |= (1u << 8);  // LS
    if (rawButtons & 0x0080u) mask |= (1u << 9);  // RS
    if (rawButtons & 0x0001u) mask |= (1u << 10); // DPad Up
    if (rawButtons & 0x0002u) mask |= (1u << 11); // DPad Down
    if (rawButtons & 0x0004u) mask |= (1u << 12); // DPad Left
    if (rawButtons & 0x0008u) mask |= (1u << 13); // DPad Right
    outSnap.buttonMask = mask;
}

void XInputGamepadPoller::pollInto(core::scene::SceneInputStateBank& bank) noexcept
{
    if (!enabled_) return;
    ensureLoaded();
#ifdef _WIN32
    if (fnGetState_ == nullptr) return;
    auto getState = reinterpret_cast<XInputGetStateFn>(fnGetState_);
    for (uint32_t i = 0; i < 4; ++i) {
        XInputStateRaw state{};
        if (getState(i, &state) == 0u /*ERROR_SUCCESS*/) {
            core::scene::GamepadSnapshot snap{};
            normalizeRawState(
                state.Gamepad.wButtons,
                state.Gamepad.bLeftTrigger,
                state.Gamepad.bRightTrigger,
                state.Gamepad.sThumbLX,
                state.Gamepad.sThumbLY,
                state.Gamepad.sThumbRX,
                state.Gamepad.sThumbRY,
                snap);
            bank.gamepads[i] = snap;
        } else {
            bank.gamepads[i] = core::scene::GamepadSnapshot{};
        }
    }
#else
    (void)bank;
#endif
}

} // namespace plugit::runtime
