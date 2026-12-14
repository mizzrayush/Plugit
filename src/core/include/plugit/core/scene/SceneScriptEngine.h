#pragma once
#include "plugit/core/scene/PhysicsToAudioRing.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <optional>
#include <unordered_map>
#include <vector>

namespace plugit::core::scene {

inline constexpr size_t kMaxScriptCanvases = 8;
inline constexpr size_t kMaxScriptOutputs = 16;
inline constexpr size_t kMaxScriptTrails = 8;

enum class ScriptElemKind : uint8_t {
    Group = 0,
    Rect,
    Circle,
    Polyline,
    Triangle,
    Star,
    Ngon,
    Text,
    Image,
    Meter,
    Steps,
    Select,
    Tilemap,
    View3D,
    Arc,
    Polygon,
    Knob,
    Slider,
    Bezier,
    FrostedPanel
};

enum class TileShape : uint8_t {
    Empty = 0,
    Solid = 1,
    HalfTop = 2,
    HalfBottom = 3,
    HalfLeft = 4,
    HalfRight = 5,
    SlopeLeft = 6,
    SlopeRight = 7,
    Platform = 8,
    Spike = 9,
    Checker = 10
};

struct ScriptTilemap {
    uint32_t cols = 16;
    uint32_t rows = 12;
    std::vector<uint8_t> cells; // TileShape values
    std::vector<uint8_t> autoTileMasks; // 4-bit N(1)|E(2)|S(4)|W(8) masks

    void resize(uint32_t w, uint32_t h);
    void setCell(uint32_t x, uint32_t y, TileShape shape);
    [[nodiscard]] uint8_t cellAt(uint32_t x, uint32_t y) const noexcept;
    void recomputeAutoTiles();
};

struct ScriptElement {
    uint64_t id = 0;
    uint64_t parentId = 0;
    std::string tag;
    ScriptElemKind kind = ScriptElemKind::Rect;
    float x = 0.0f, y = 0.0f, w = 80.0f, h = 40.0f;
    float rotationDeg = 0.0f;
    float alpha = 1.0f;
    float scale = 1.0f;
    float cornerRadius = 4.0f;
    float value = 0.5f;
    int points = 5;
    uint32_t fillArgb = 0xff22d3eeu;
    uint32_t strokeArgb = 0xffffffffu;
    float revealFrac = 1.0f;   // For Group reveal / revealFrom masking
    std::string revealFrom{"left"};
    float startAngleDeg = -135.0f;
    float endAngleDeg = 135.0f;
    uint32_t gradientEndArgb = 0; // Non-zero enables gradient fill toward this color
    float gradientAngleDeg = 90.0f;
    bool radialGradient = false;
    float glowRadius = 0.0f;
    float blurRadius = 0.0f;
    bool usePolarHitTest = false;
    float innerRadius = 0.0f;
    Vec2 bezierCp1{0.0f, 0.0f};
    Vec2 bezierCp2{0.0f, 0.0f};
    std::string text;
    std::vector<Vec2> polyPts;
    std::shared_ptr<ScriptTilemap> tilemap;
    struct Prim3D {
        std::string kind{"sphere"};
        float x = 0.0f, y = 0.0f, z = 0.0f, r = 0.5f;
        float metallic = 0.8f, roughness = 0.25f;
        uint32_t colorArgb = 0xff38bdf8u;
    };
    std::vector<Prim3D> scene3dPrims;
};

struct ScriptNoteEvent {
    uint8_t note = 60;
    uint8_t velocity = 100;
    bool noteOn = true;
    uint8_t status = 0x90;
};

struct ScriptTweenAnim {
    uint64_t targetElemId = 0;
    std::string prop{"x"}; // x|y|w|h|alpha|rotation|value|reveal
    float startVal = 0.0f;
    float endVal = 0.0f;
    float elapsedSec = 0.0f;
    float durationSec = 0.25f;
    EasingKind easing = EasingKind::OutCubic;
    bool started = false;
    bool finished = false;
};

struct ScriptBindRule {
    uint64_t elemId = 0;
    std::string prop;
    std::string sourceSignal; // e.g. "rms", "P1", "mouseX"
    float minOut = 0.0f;
    float maxOut = 1.0f;
};

struct ScriptCanvasState {
    uint32_t canvasIndex1Based = 1; // 1..8
    float width = 640.0f;
    float height = 400.0f;
    uint32_t bgArgb = 0xff0d131au;
    bool showCode = false;
    std::vector<ScriptElement> elements;
    std::vector<ScriptTweenAnim> animations;
    std::vector<ScriptBindRule> binds;
    uint32_t activeTrails = 0;

    ScriptElement* findByTag(std::string_view tag);
    ScriptElement* findById(uint64_t id);
};

class QuickJsSceneSandbox;

// Pure retained-mode Script evaluator backed by sandboxed QuickJS-ng ES2023 runtime, CSS unit math,
// save slots, animation/pointer events, and 2s watchdog execution engine (5.81).
class SceneScriptEngine {
public:
    SceneScriptEngine();
    ~SceneScriptEngine();

    SceneScriptEngine(const SceneScriptEngine&) = delete;
    SceneScriptEngine& operator=(const SceneScriptEngine&) = delete;

    [[nodiscard]] static float evalCssUnit(std::string_view expr, float canvasW, float canvasH);

    // Executes script with strict watchdog deadline (returns false on timeout or syntax error)
    bool executeScript(
        std::string_view source,
        double timeSec,
        uint32_t watchdogMs,
        const std::atomic<bool>& abortFlag);

    void stepAnimations(float dtSec, float rms, float mouseX, float mouseY);
    void stepTick(float dtSec);

    bool dispatchPointerEvent(
        uint32_t canvasIdx1Based,
        uint64_t elemId,
        std::string_view eventName,
        float localX,
        float localY,
        float wheelDelta = 0.0f);

    bool dispatchInputEvent(
        std::string_view eventType,
        int keyCode,
        float x,
        float y,
        bool down);

    bool dispatchButtonEvent(std::string_view buttonId, bool down, int padIdx = 0);

    void setInputParam(uint32_t index1Based, float value) noexcept;
    void setCvInput(uint32_t idx0Based, float value) noexcept;
    [[nodiscard]] float readCvInput(uint32_t idx0Based) const noexcept;
    void setAudioSnapshot(float rms, float peak, float timeSec, float beat, float bpm) noexcept;
    void setMouseSnapshot(float normX, float normY, bool down) noexcept;
    void setKeyDown(uint8_t keyCode, bool down) noexcept;
    void setGamepadSnapshot(uint32_t padIndex, const GamepadSnapshot& snap) noexcept;
    void queueNoteEvent(uint8_t midiNote, uint8_t velocity, bool noteOn = true);
    void queueMidiCc(uint8_t ccNum, uint8_t value, uint8_t channel = 0);
    [[nodiscard]] std::vector<ScriptNoteEvent> drainPendingNotes();
    size_t drainPendingNotesNoexcept(std::span<ScriptNoteEvent> out) noexcept;

    [[nodiscard]] ScriptCanvasState& canvas(uint32_t index1Based);
    [[nodiscard]] const ScriptCanvasState& canvas(uint32_t index1Based) const;

    [[nodiscard]] float readOutput(uint32_t index1Based) const noexcept;
    [[nodiscard]] std::string lastPrintLog() const;
    [[nodiscard]] std::string lastError() const;
    [[nodiscard]] bool timedOut() const noexcept { return timedOut_.load(std::memory_order_acquire); }

    std::unordered_map<std::string, double>& persistentState() noexcept { return persistentState_; }
    const std::unordered_map<std::string, double>& persistentState() const noexcept { return persistentState_; }
    std::unordered_map<std::string, std::string>& persistentStateJson() noexcept { return persistentStateJson_; }
    const std::unordered_map<std::string, std::string>& persistentStateJson() const noexcept { return persistentStateJson_; }

    void saveGameSlot(uint32_t slot, std::string key, double value);
    [[nodiscard]] double loadGameSlot(uint32_t slot, std::string_view key, double fallback = 0.0) const;
    void saveGameSlotString(uint32_t slot, std::string key, std::string value);
    [[nodiscard]] std::optional<std::string> loadGameSlotString(uint32_t slot, std::string_view key) const;
    void saveGameSlotBool(uint32_t slot, std::string key, bool value);
    [[nodiscard]] std::optional<bool> loadGameSlotBool(uint32_t slot, std::string_view key) const;
    void setSaveFilePath(std::string path);
    static bool validateScriptSyntax(std::string_view source, std::string& outErr, uint32_t& outLine);
    [[nodiscard]] const std::string& saveFilePath() const noexcept { return saveFilePath_; }
    bool saveGameSlotsToDisk() const;
    bool loadGameSlotsFromDisk();

private:
    friend class QuickJsSceneSandbox;
    friend class QuickJsBindingsHelper;

    std::array<ScriptCanvasState, kMaxScriptCanvases> canvases_;
    std::array<std::atomic<float>, kMaxScriptOutputs> outputs_{};
    std::array<float, 60> inputParams_{};
    float audioRms_ = 0.0f, audioPeak_ = 0.0f, audioTimeSec_ = 0.0f, audioBeat_ = 0.0f, audioBpm_ = 120.0f;
    float mouseNormX_ = 0.5f, mouseNormY_ = 0.5f;
    bool mouseDown_ = false;
    std::array<bool, 256> keyStates_{};
    std::array<GamepadSnapshot, 4> gamepadSnapshots_{};
    mutable std::mutex noteMutex_;
    std::vector<ScriptNoteEvent> pendingNotes_;
    std::array<ScriptNoteEvent, 256> rtMidiRing_{};
    std::atomic<uint32_t> rtMidiWrite_{0};
    std::atomic<uint32_t> rtMidiRead_{0};
    std::array<std::atomic<float>, 4> cvInputs_{};
    std::unordered_map<std::string, double> persistentState_;
    std::unordered_map<std::string, std::string> persistentStateJson_;
    std::unordered_map<uint32_t, std::unordered_map<std::string, double>> gameSlots_;
    std::unordered_map<uint32_t, std::unordered_map<std::string, std::string>> gameSlotsStr_;
    std::unordered_map<uint32_t, std::unordered_map<std::string, bool>> gameSlotsBool_;
    std::string saveFilePath_;
    std::string printLog_;
    std::string lastError_;
    std::atomic<bool> timedOut_{false};
    uint64_t nextElemId_ = 1;
    std::unique_ptr<QuickJsSceneSandbox> jsSandbox_;
};

// One dedicated worker thread per Script node isolating script execution & enforcing the 2s watchdog (5.81).
class SceneScriptWorker {
public:
    explicit SceneScriptWorker(uint32_t defaultWatchdogMs = 2000);
    ~SceneScriptWorker();

    void submitScript(std::string source, double timeSec = 0.0, uint32_t overrideWatchdogMs = 0);
    [[nodiscard]] bool waitUntilIdle(uint32_t maxWaitMs = 2500);
    [[nodiscard]] bool isBusy() const noexcept { return busy_.load(std::memory_order_acquire); }

    [[nodiscard]] float readOutput(uint32_t index1Based) const noexcept;
    void setCvInput(uint32_t idx0Based, float value) noexcept { engine_.setCvInput(idx0Based, value); }
    size_t drainMidiNotesNoexcept(std::span<ScriptNoteEvent> out) noexcept { return engine_.drainPendingNotesNoexcept(out); }
    [[nodiscard]] bool timedOut() const noexcept;
    [[nodiscard]] std::string lastError() const;
    [[nodiscard]] std::string lastPrintLog() const;
    [[nodiscard]] SceneScriptEngine& engine() noexcept { return engine_; }

private:
    void workerMain();

    uint32_t defaultWatchdogMs_ = 2000;
    SceneScriptEngine engine_;
    std::array<std::atomic<float>, kMaxScriptOutputs> atomicOutputs_{};
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> abortCurrent_{false};
    std::atomic<bool> busy_{false};

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::condition_variable doneCv_;
    bool hasPendingJob_ = false;
    std::string pendingSource_;
    double pendingTimeSec_ = 0.0;
    uint32_t pendingWatchdogMs_ = 2000;
    std::string cachedError_;
    std::string cachedPrintLog_;
    std::thread thread_;
};

} // namespace plugit::core::scene
