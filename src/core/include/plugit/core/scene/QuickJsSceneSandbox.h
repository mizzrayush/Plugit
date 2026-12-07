#pragma once
#include "plugit/core/scene/SceneScriptEngine.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

struct JSRuntime;
struct JSContext;

namespace plugit::core::scene {

// Runs untrusted ES2023 user scripts inside an isolated QuickJS-ng VM (32 MB heap cap, 512 KB stack,
// zero OS/FS/Require access, deterministic JS_SetInterruptHandler watchdog, and retained event callbacks).
class QuickJsSceneSandbox {
public:
    struct CallbackStore;

    explicit QuickJsSceneSandbox(SceneScriptEngine& engine);
    ~QuickJsSceneSandbox();

    QuickJsSceneSandbox(const QuickJsSceneSandbox&) = delete;
    QuickJsSceneSandbox& operator=(const QuickJsSceneSandbox&) = delete;

    bool execute(
        std::string_view source,
        double timeSec,
        uint32_t watchdogMs,
        const std::atomic<bool>& abortFlag,
        bool& outTimedOut,
        std::string& outError);

    bool dispatchEvent(
        uint32_t canvasIdx1Based,
        uint64_t elemId,
        std::string_view eventName,
        float x,
        float y,
        float wheelDelta,
        uint32_t watchdogMs = 200);

    bool dispatchTick(float dtSec, uint32_t watchdogMs = 200);
    bool dispatchInput(
        std::string_view eventType,
        int keyCode,
        float x,
        float y,
        bool down,
        uint32_t watchdogMs = 200);

    bool dispatchButton(
        std::string_view buttonId,
        bool down,
        int padIdx = 0,
        uint32_t watchdogMs = 200);

    void clearCallbacks();

private:
    void ensureRuntime();
    void destroyRuntime();
    void registerBindings();
    void installBootstrapScript();
    [[nodiscard]] bool checkWatchdogTick() const noexcept;
    [[nodiscard]] std::string formatException() const;

    static int interruptHandler(JSRuntime* rt, void* opaque);

    friend class QuickJsBindingsHelper;

    SceneScriptEngine& engine_;
    JSRuntime* runtime_ = nullptr;
    JSContext* ctx_ = nullptr;
    std::unique_ptr<CallbackStore> cbStore_;
    mutable std::mutex execMutex_;

    std::chrono::steady_clock::time_point execStart_{};
    uint32_t execBudgetMs_ = 2000;
    const std::atomic<bool>* activeAbortFlag_ = nullptr;
    bool interruptTimedOut_ = false;
    double currentTimeSec_ = 0.0;
};

} // namespace plugit::core::scene
