#include "QuickJsInternal.h"
#include <algorithm>

namespace plugit::core::scene {

QuickJsSceneSandbox::QuickJsSceneSandbox(SceneScriptEngine& engine)
    : engine_(engine)
    , cbStore_(std::make_unique<CallbackStore>())
{
}

QuickJsSceneSandbox::~QuickJsSceneSandbox()
{
    std::lock_guard<std::mutex> lock(execMutex_);
    destroyRuntime();
}

void QuickJsSceneSandbox::clearCallbacks()
{
    std::lock_guard<std::mutex> lock(execMutex_);
    if (!cbStore_) return;
    if (ctx_ != nullptr) {
        for (auto& e : cbStore_->entries) {
            if (!JS_IsUndefined(e.fn))
                JS_FreeValue(ctx_, e.fn);
        }
    }
    cbStore_->entries.clear();
}

void QuickJsSceneSandbox::destroyRuntime()
{
    if (cbStore_) {
        if (ctx_ != nullptr) {
            for (auto& e : cbStore_->entries) {
                if (!JS_IsUndefined(e.fn))
                    JS_FreeValue(ctx_, e.fn);
            }
        }
        cbStore_->entries.clear();
    }
    if (ctx_ != nullptr) {
        JS_FreeContext(ctx_);
        ctx_ = nullptr;
    }
    if (runtime_ != nullptr) {
        JS_FreeRuntime(runtime_);
        runtime_ = nullptr;
    }
}

void QuickJsSceneSandbox::ensureRuntime()
{
    if (runtime_ != nullptr && ctx_ != nullptr)
        return;

    runtime_ = JS_NewRuntime();
    JS_SetMemoryLimit(runtime_, 32u * 1024u * 1024u);
    JS_SetMaxStackSize(runtime_, 512u * 1024u);
    JS_SetInterruptHandler(runtime_, &QuickJsSceneSandbox::interruptHandler, this);

    ctx_ = JS_NewContext(runtime_);
    JS_SetContextOpaque(ctx_, this);

    registerBindings();
    installBootstrapScript();
}

void QuickJsSceneSandbox::registerBindings()
{
    QuickJsBindingsHelper::registerHostBindings(*this, ctx_);
}

void QuickJsSceneSandbox::installBootstrapScript()
{
    QuickJsBindingsHelper::installJsApiBootstrap(*this, ctx_);
}

bool QuickJsSceneSandbox::checkWatchdogTick() const noexcept
{
    if (activeAbortFlag_ != nullptr && activeAbortFlag_->load(std::memory_order_relaxed))
        return true;
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - execStart_).count();
    return elapsedMs >= static_cast<long long>(execBudgetMs_);
}

int QuickJsSceneSandbox::interruptHandler(JSRuntime*, void* opaque)
{
    auto* self = static_cast<QuickJsSceneSandbox*>(opaque);
    if (self == nullptr) return 0;
    if (self->checkWatchdogTick()) {
        self->interruptTimedOut_ = true;
        return 1;
    }
    return 0;
}

std::string QuickJsSceneSandbox::formatException() const
{
    if (ctx_ == nullptr) return "QuickJS context unavailable";
    JSValue ex = JS_GetException(ctx_);
    const char* msg = JS_ToCString(ctx_, ex);
    std::string out = msg ? msg : "Script execution error";
    if (msg != nullptr) JS_FreeCString(ctx_, msg);

    JSValue stack = JS_GetPropertyStr(ctx_, ex, "stack");
    if (!JS_IsUndefined(stack) && !JS_IsNull(stack)) {
        const char* st = JS_ToCString(ctx_, stack);
        if (st != nullptr && st[0] != '\0') {
            out += "\n";
            out += st;
        }
        if (st != nullptr) JS_FreeCString(ctx_, st);
    }
    JS_FreeValue(ctx_, stack);
    JS_FreeValue(ctx_, ex);
    return out;
}

bool QuickJsSceneSandbox::execute(
    std::string_view source,
    double timeSec,
    uint32_t watchdogMs,
    const std::atomic<bool>& abortFlag,
    bool& outTimedOut,
    std::string& outError)
{
    std::lock_guard<std::mutex> lock(execMutex_);
    outTimedOut = false;
    outError.clear();

    // Reset runtime cleanly between top-level script executions to isolate retained callbacks & leaks
    destroyRuntime();
    for (auto& c : engine_.canvases_) {
        c.elements.clear();
        c.animations.clear();
        c.binds.clear();
        c.activeTrails = 0;
    }
    engine_.nextElemId_ = 1;
    engine_.printLog_.clear();

    currentTimeSec_ = timeSec;
    execBudgetMs_ = std::max(5u, watchdogMs);
    activeAbortFlag_ = &abortFlag;
    interruptTimedOut_ = false;
    execStart_ = std::chrono::steady_clock::now();

    ensureRuntime();
    JS_UpdateStackTop(runtime_);

    // Update global audio/time convenience variable
    JSValue g = JS_GetGlobalObject(ctx_);
    JS_SetPropertyStr(ctx_, g, "__plugitTimeSec", JS_NewFloat64(ctx_, timeSec));
    JS_FreeValue(ctx_, g);

    const std::string code(source);
    JSValue res = JS_Eval(ctx_, code.c_str(), code.size(), "scene_script.js", JS_EVAL_TYPE_GLOBAL);

    bool ok = true;
    if (JS_IsException(res)) {
        ok = false;
        if (interruptTimedOut_) {
            outTimedOut = true;
            outError = "Script watchdog exceeded " + std::to_string(execBudgetMs_) + " ms cap";
            JSValue ex = JS_GetException(ctx_);
            JS_FreeValue(ctx_, ex);
            JS_FreeValue(ctx_, res);
            res = JS_UNDEFINED;
            destroyRuntime();
        } else {
            outError = formatException();
        }
    } else if (checkWatchdogTick()) {
        ok = false;
        outTimedOut = true;
        outError = "Script watchdog exceeded " + std::to_string(execBudgetMs_) + " ms cap";
        JS_FreeValue(ctx_, res);
        res = JS_UNDEFINED;
        destroyRuntime();
    }

    if (ctx_ != nullptr)
        JS_FreeValue(ctx_, res);

    if (ok && ctx_ != nullptr && cbStore_) {
        // Auto-discover top-level MNodes-style global functions: function onStart(), onTick(dt), onInput(n,v,t), onKey(name,down), onButton(name,down,pad)
        JSValue gObj = JS_GetGlobalObject(ctx_);
        auto checkGlobalHook = [&](const char* globalName, const char* cbEvt) {
            JSValue val = JS_GetPropertyStr(ctx_, gObj, globalName);
            if (JS_IsFunction(ctx_, val)) {
                JSValue tag = JS_GetPropertyStr(ctx_, val, "__plugitRegistrar");
                const bool isRegistrar = (JS_ToBool(ctx_, tag) > 0);
                JS_FreeValue(ctx_, tag);
                if (!isRegistrar) {
                    cbStore_->entries.push_back(JsCallbackEntry{0, 0, cbEvt, val});
                    return;
                }
            }
            JS_FreeValue(ctx_, val);
        };
        checkGlobalHook("onStart",  "__start");
        checkGlobalHook("onTick",   "__tick");
        checkGlobalHook("onInput",  "__input");
        checkGlobalHook("onKey",    "__key");
        checkGlobalHook("onButton", "__button");
        JS_FreeValue(ctx_, gObj);

        const size_t nCbs = cbStore_->entries.size();
        for (size_t i = 0; i < nCbs; ++i) {
            const auto& e = cbStore_->entries[i];
            if (e.canvasIdx != 0 || e.elemId != 0 || e.eventName != "__start")
                continue;
            JSValue fn = JS_DupValue(ctx_, e.fn);
            JSValue g = JS_GetGlobalObject(ctx_);
            JSValue ret = JS_Call(ctx_, fn, g, 0, nullptr);
            JS_FreeValue(ctx_, g);
            JS_FreeValue(ctx_, fn);
            if (JS_IsException(ret)) {
                ok = false;
                if (interruptTimedOut_) {
                    outTimedOut = true;
                    outError = "Script watchdog exceeded " + std::to_string(execBudgetMs_) + " ms cap";
                    JSValue ex = JS_GetException(ctx_);
                    JS_FreeValue(ctx_, ex);
                } else {
                    outError = formatException();
                }
                JS_FreeValue(ctx_, ret);
                break;
            }
            JS_FreeValue(ctx_, ret);
        }
    }

    activeAbortFlag_ = nullptr;
    return ok;
}

bool QuickJsSceneSandbox::dispatchTick(float dtSec, uint32_t watchdogMs)
{
    std::lock_guard<std::mutex> lock(execMutex_);
    if (ctx_ == nullptr || runtime_ == nullptr || !cbStore_)
        return false;

    bool hasTick = false;
    for (const auto& e : cbStore_->entries) {
        if (e.canvasIdx == 0 && e.elemId == 0 && e.eventName == "__tick") { hasTick = true; break; }
    }
    if (!hasTick) return false;

    JS_UpdateStackTop(runtime_);
    std::atomic<bool> neverAbort{false};
    execBudgetMs_ = std::max(5u, watchdogMs);
    activeAbortFlag_ = &neverAbort;
    interruptTimedOut_ = false;
    execStart_ = std::chrono::steady_clock::now();

    bool firedAny = false;
    const size_t n = cbStore_->entries.size();
    for (size_t i = 0; i < n; ++i) {
        const auto& e = cbStore_->entries[i];
        if (e.canvasIdx != 0 || e.elemId != 0 || e.eventName != "__tick") continue;
        JSValue fn = JS_DupValue(ctx_, e.fn);
        JSValue args[2] = {
            JS_NewFloat64(ctx_, static_cast<double>(dtSec)),
            JS_NewFloat64(ctx_, static_cast<double>(engine_.audioTimeSec_))
        };
        JSValue g = JS_GetGlobalObject(ctx_);
        JSValue ret = JS_Call(ctx_, fn, g, 2, args);
        JS_FreeValue(ctx_, g);
        JS_FreeValue(ctx_, args[0]);
        JS_FreeValue(ctx_, args[1]);
        JS_FreeValue(ctx_, fn);
        firedAny = true;
        if (JS_IsException(ret)) engine_.lastError_ = formatException();
        JS_FreeValue(ctx_, ret);
    }
    activeAbortFlag_ = nullptr;
    return firedAny;
}

bool QuickJsSceneSandbox::dispatchInput(
    std::string_view eventType,
    int keyCode,
    float x,
    float y,
    bool down,
    uint32_t watchdogMs)
{
    std::lock_guard<std::mutex> lock(execMutex_);
    if (ctx_ == nullptr || runtime_ == nullptr || !cbStore_)
        return false;

    bool hasInp = false;
    bool hasKeyCb = false;
    bool hasBtnCb = false;
    for (const auto& e : cbStore_->entries) {
        if (e.canvasIdx == 0 && e.elemId == 0 && e.eventName == "__input") hasInp = true;
        if (e.canvasIdx == 0 && e.elemId == 0 && e.eventName == "__key") hasKeyCb = true;
        if (e.canvasIdx == 0 && e.elemId == 0 && e.eventName == "__button") hasBtnCb = true;
    }
    if (!hasInp && !hasKeyCb && !hasBtnCb) return false;

    JS_UpdateStackTop(runtime_);
    std::atomic<bool> neverAbort{false};
    execBudgetMs_ = std::max(5u, watchdogMs);
    activeAbortFlag_ = &neverAbort;
    interruptTimedOut_ = false;
    execStart_ = std::chrono::steady_clock::now();

    auto normalizeKeyName = [](int kc) -> std::string {
        if (kc == 0x81 || kc == 37) return "Left";
        if (kc == 0x82 || kc == 39) return "Right";
        if (kc == 0x83 || kc == 38) return "Up";
        if (kc == 0x84 || kc == 40) return "Down";
        if (kc == 32) return "Space";
        if (kc == 13) return "Enter";
        if (kc == 27) return "Escape";
        if (kc >= 33 && kc < 127)
            return std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(kc))));
        return "Key" + std::to_string(kc);
    };

    bool firedAny = false;
    const size_t n = cbStore_->entries.size();
    const bool isKeyEvent = (eventType == "keyDown" || eventType == "keyUp");
    const std::string keyName = normalizeKeyName(keyCode);

    for (size_t i = 0; i < n; ++i) {
        const auto& e = cbStore_->entries[i];
        if (e.canvasIdx != 0 || e.elemId != 0) continue;
        if (e.eventName == "__input") {
            JSValue fn = JS_DupValue(ctx_, e.fn);
            JSValue evt = JS_NewObject(ctx_);
            JS_SetPropertyStr(ctx_, evt, "type", JS_NewStringLen(ctx_, eventType.data(), eventType.size()));
            JS_SetPropertyStr(ctx_, evt, "key", JS_NewInt32(ctx_, keyCode));
            JS_SetPropertyStr(ctx_, evt, "keyName", JS_NewStringLen(ctx_, keyName.data(), keyName.size()));
            JS_SetPropertyStr(ctx_, evt, "x", JS_NewFloat64(ctx_, static_cast<double>(x)));
            JS_SetPropertyStr(ctx_, evt, "y", JS_NewFloat64(ctx_, static_cast<double>(y)));
            JS_SetPropertyStr(ctx_, evt, "down", JS_NewBool(ctx_, down));
            JSValue g = JS_GetGlobalObject(ctx_);
            JSValue ret = JS_Call(ctx_, fn, g, 1, &evt);
            JS_FreeValue(ctx_, g);
            JS_FreeValue(ctx_, evt);
            JS_FreeValue(ctx_, fn);
            firedAny = true;
            if (JS_IsException(ret)) engine_.lastError_ = formatException();
            JS_FreeValue(ctx_, ret);
        } else if (isKeyEvent && e.eventName == "__key") {
            JSValue fn = JS_DupValue(ctx_, e.fn);
            JSValue args[2] = {
                JS_NewStringLen(ctx_, keyName.data(), keyName.size()),
                JS_NewBool(ctx_, down)
            };
            JSValue g = JS_GetGlobalObject(ctx_);
            JSValue ret = JS_Call(ctx_, fn, g, 2, args);
            JS_FreeValue(ctx_, g);
            JS_FreeValue(ctx_, args[0]);
            JS_FreeValue(ctx_, args[1]);
            JS_FreeValue(ctx_, fn);
            firedAny = true;
            if (JS_IsException(ret)) engine_.lastError_ = formatException();
            JS_FreeValue(ctx_, ret);
        } else if (eventType == "button" && e.eventName == "__button") {
            JSValue fn = JS_DupValue(ctx_, e.fn);
            const std::string btnName = "btn_" + std::to_string(keyCode);
            JSValue args[3] = {
                JS_NewStringLen(ctx_, btnName.data(), btnName.size()),
                JS_NewBool(ctx_, down),
                JS_NewInt32(ctx_, keyCode)
            };
            JSValue g = JS_GetGlobalObject(ctx_);
            JSValue ret = JS_Call(ctx_, fn, g, 3, args);
            JS_FreeValue(ctx_, g);
            JS_FreeValue(ctx_, args[0]);
            JS_FreeValue(ctx_, args[1]);
            JS_FreeValue(ctx_, args[2]);
            JS_FreeValue(ctx_, fn);
            firedAny = true;
            if (JS_IsException(ret)) engine_.lastError_ = formatException();
            JS_FreeValue(ctx_, ret);
        }
    }
    activeAbortFlag_ = nullptr;
    return firedAny;
}

bool QuickJsSceneSandbox::dispatchEvent(
    uint32_t canvasIdx1Based,
    uint64_t elemId,
    std::string_view eventName,
    float x,
    float y,
    float wheelDelta,
    uint32_t watchdogMs)
{
    std::lock_guard<std::mutex> lock(execMutex_);
    if (ctx_ == nullptr || runtime_ == nullptr || !cbStore_)
        return false;

    JS_UpdateStackTop(runtime_);
    std::atomic<bool> neverAbort{false};
    execBudgetMs_ = std::max(5u, watchdogMs);
    activeAbortFlag_ = &neverAbort;
    interruptTimedOut_ = false;
    execStart_ = std::chrono::steady_clock::now();

    bool firedAny = false;
    const size_t n = cbStore_->entries.size();
    for (size_t i = 0; i < n; ++i) {
        if (cbStore_->entries[i].canvasIdx != canvasIdx1Based
            || cbStore_->entries[i].elemId != elemId
            || cbStore_->entries[i].eventName != eventName)
            continue;

        JSValue fn = JS_DupValue(ctx_, cbStore_->entries[i].fn);
        JSValue evt = JS_NewObject(ctx_);
        JS_SetPropertyStr(ctx_, evt, "type", JS_NewStringLen(ctx_, eventName.data(), eventName.size()));
        JS_SetPropertyStr(ctx_, evt, "x", JS_NewFloat64(ctx_, static_cast<double>(x)));
        JS_SetPropertyStr(ctx_, evt, "y", JS_NewFloat64(ctx_, static_cast<double>(y)));
        JS_SetPropertyStr(ctx_, evt, "wheelDelta", JS_NewFloat64(ctx_, static_cast<double>(wheelDelta)));
        JS_SetPropertyStr(ctx_, evt, "targetId", JS_NewFloat64(ctx_, static_cast<double>(elemId)));

        JSValue g = JS_GetGlobalObject(ctx_);
        JSValue ret = JS_Call(ctx_, fn, g, 1, &evt);
        JS_FreeValue(ctx_, g);
        JS_FreeValue(ctx_, evt);
        JS_FreeValue(ctx_, fn);
        firedAny = true;

        if (JS_IsException(ret)) {
            engine_.lastError_ = formatException();
        }
        JS_FreeValue(ctx_, ret);
    }

    activeAbortFlag_ = nullptr;
    return firedAny;
}

bool QuickJsSceneSandbox::dispatchButton(
    std::string_view buttonId,
    bool down,
    int padIdx,
    uint32_t watchdogMs)
{
    std::lock_guard<std::mutex> lock(execMutex_);
    if (ctx_ == nullptr || runtime_ == nullptr || !cbStore_)
        return false;

    bool hasBtn = false;
    for (const auto& e : cbStore_->entries) {
        if (e.canvasIdx == 0 && e.elemId == 0 && e.eventName == "__button") { hasBtn = true; break; }
    }
    if (!hasBtn) return false;

    JS_UpdateStackTop(runtime_);
    std::atomic<bool> neverAbort{false};
    execBudgetMs_ = std::max(5u, watchdogMs);
    activeAbortFlag_ = &neverAbort;
    interruptTimedOut_ = false;
    execStart_ = std::chrono::steady_clock::now();

    bool firedAny = false;
    const size_t n = cbStore_->entries.size();
    for (size_t i = 0; i < n; ++i) {
        const auto& e = cbStore_->entries[i];
        if (e.canvasIdx != 0 || e.elemId != 0 || e.eventName != "__button") continue;
        JSValue fn = JS_DupValue(ctx_, e.fn);
        JSValue args[3] = {
            JS_NewStringLen(ctx_, buttonId.data(), buttonId.size()),
            JS_NewBool(ctx_, down),
            JS_NewInt32(ctx_, padIdx)
        };
        JSValue g = JS_GetGlobalObject(ctx_);
        JSValue ret = JS_Call(ctx_, fn, g, 3, args);
        JS_FreeValue(ctx_, g);
        JS_FreeValue(ctx_, args[0]);
        JS_FreeValue(ctx_, args[1]);
        JS_FreeValue(ctx_, args[2]);
        JS_FreeValue(ctx_, fn);
        firedAny = true;
        if (JS_IsException(ret)) engine_.lastError_ = formatException();
        JS_FreeValue(ctx_, ret);
    }
    activeAbortFlag_ = nullptr;
    return firedAny;
}

bool SceneScriptEngine::validateScriptSyntax(std::string_view source, std::string& outErr, uint32_t& outLine)
{
    outErr.clear();
    outLine = 0;
    if (source.empty())
        return true;

    JSRuntime* rt = JS_NewRuntime();
    if (!rt)
        return true;
    JSContext* ctx = JS_NewContext(rt);
    bool ok = true;
    if (ctx) {
        std::string srcStr(source);
        JSValue compiled = JS_Eval(ctx, srcStr.c_str(), srcStr.size(), "<plugit-script-check>", JS_EVAL_FLAG_COMPILE_ONLY);
        if (JS_IsException(compiled)) {
            ok = false;
            JSValue exc = JS_GetException(ctx);
            const char* msg = JS_ToCString(ctx, exc);
            outErr = msg ? std::string(msg) : std::string("JavaScript syntax error.");
            if (msg) JS_FreeCString(ctx, msg);

            JSValue lineVal = JS_GetPropertyStr(ctx, exc, "lineNumber");
            int32_t ln = 0;
            if (!JS_IsUndefined(lineVal) && JS_ToInt32(ctx, &ln, lineVal) == 0 && ln > 0)
                outLine = static_cast<uint32_t>(ln);
            JS_FreeValue(ctx, lineVal);
            JS_FreeValue(ctx, exc);
        } else {
            JS_FreeValue(ctx, compiled);
        }
        JS_FreeContext(ctx);
    }
    JS_FreeRuntime(rt);
    return ok;
}

} // namespace plugit::core::scene
