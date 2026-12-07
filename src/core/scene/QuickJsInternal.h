#pragma once

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4100 4244 4245 4267 4996)
#endif
extern "C" {
#include <quickjs.h>
}
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include "plugit/core/scene/QuickJsSceneSandbox.h"
#include <string>
#include <vector>

namespace plugit::core::scene {

struct JsCallbackEntry {
    uint32_t canvasIdx = 1;
    uint64_t elemId = 0;
    std::string eventName;
    JSValue fn = JS_UNDEFINED;
};

struct QuickJsSceneSandbox::CallbackStore {
    std::vector<JsCallbackEntry> entries;
};

class QuickJsBindingsHelper {
public:
    static void registerHostBindings(QuickJsSceneSandbox& sandbox, JSContext* ctx);
    static void installJsApiBootstrap(QuickJsSceneSandbox& sandbox, JSContext* ctx);

    static SceneScriptEngine& eng(QuickJsSceneSandbox* sb) noexcept { return sb->engine_; }
    static QuickJsSceneSandbox::CallbackStore* cbStore(QuickJsSceneSandbox* sb) noexcept { return sb->cbStore_.get(); }
    static uint64_t allocElemId(QuickJsSceneSandbox* sb) noexcept { return sb->engine_.nextElemId_++; }
    static void storeOutput(QuickJsSceneSandbox* sb, size_t idx0, float v) noexcept { sb->engine_.outputs_[idx0].store(v, std::memory_order_release); }
    static float inputParam(const QuickJsSceneSandbox* sb, size_t idx0) noexcept { return sb->engine_.inputParams_[idx0]; }
    static auto& persistentState(QuickJsSceneSandbox* sb) noexcept { return sb->engine_.persistentState_; }
    static auto& persistentStateJson(QuickJsSceneSandbox* sb) noexcept { return sb->engine_.persistentStateJson_; }
    static auto& gameSlots(QuickJsSceneSandbox* sb) noexcept { return sb->engine_.gameSlots_; }
    static auto& gameSlotsStr(QuickJsSceneSandbox* sb) noexcept { return sb->engine_.gameSlotsStr_; }
    static auto& gameSlotsBool(QuickJsSceneSandbox* sb) noexcept { return sb->engine_.gameSlotsBool_; }
    static std::string& printLog(QuickJsSceneSandbox* sb) noexcept { return sb->engine_.printLog_; }
    static float audioRms(const QuickJsSceneSandbox* sb) noexcept { return sb->engine_.audioRms_; }
    static float audioPeak(const QuickJsSceneSandbox* sb) noexcept { return sb->engine_.audioPeak_; }
    static float audioTime(const QuickJsSceneSandbox* sb) noexcept { return sb->engine_.audioTimeSec_; }
    static float audioBeat(const QuickJsSceneSandbox* sb) noexcept { return sb->engine_.audioBeat_; }
    static float audioBpm(const QuickJsSceneSandbox* sb) noexcept { return sb->engine_.audioBpm_; }
    static float mouseX(const QuickJsSceneSandbox* sb) noexcept { return sb->engine_.mouseNormX_; }
    static float mouseY(const QuickJsSceneSandbox* sb) noexcept { return sb->engine_.mouseNormY_; }
    static bool mouseDown(const QuickJsSceneSandbox* sb) noexcept { return sb->engine_.mouseDown_; }
    static bool keyDown(const QuickJsSceneSandbox* sb, size_t kc) noexcept { return sb->engine_.keyStates_[kc]; }
    static GamepadSnapshot gamepad(const QuickJsSceneSandbox* sb, size_t idx) noexcept { return sb->engine_.gamepadSnapshots_[idx & 3u]; }
};

} // namespace plugit::core::scene
