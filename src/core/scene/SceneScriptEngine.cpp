#include "plugit/core/scene/SceneScriptEngine.h"
#include "plugit/core/scene/QuickJsSceneSandbox.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace plugit::core::scene {

void ScriptTilemap::resize(uint32_t w, uint32_t h)
{
    cols = std::clamp(w, 1u, 128u);
    rows = std::clamp(h, 1u, 128u);
    cells.assign(static_cast<size_t>(cols) * rows, 0u);
    autoTileMasks.assign(static_cast<size_t>(cols) * rows, 0u);
}

void ScriptTilemap::setCell(uint32_t x, uint32_t y, TileShape shape)
{
    if (x >= cols || y >= rows) return;
    cells[static_cast<size_t>(y) * cols + x] = static_cast<uint8_t>(shape);
}

uint8_t ScriptTilemap::cellAt(uint32_t x, uint32_t y) const noexcept
{
    if (x >= cols || y >= rows) return 0u;
    const size_t idx = static_cast<size_t>(y) * cols + x;
    return idx < cells.size() ? cells[idx] : 0u;
}

void ScriptTilemap::recomputeAutoTiles()
{
    autoTileMasks.assign(static_cast<size_t>(cols) * rows, 0u);
    for (uint32_t y = 0; y < rows; ++y) {
        for (uint32_t x = 0; x < cols; ++x) {
            if (cellAt(x, y) == 0u) continue;
            uint8_t mask = 0u;
            if (y > 0 && cellAt(x, y - 1) != 0u) mask |= 1u;          // North
            if (x + 1 < cols && cellAt(x + 1, y) != 0u) mask |= 2u;   // East
            if (y + 1 < rows && cellAt(x, y + 1) != 0u) mask |= 4u;   // South
            if (x > 0 && cellAt(x - 1, y) != 0u) mask |= 8u;          // West
            autoTileMasks[static_cast<size_t>(y) * cols + x] = mask;
        }
    }
}

ScriptElement* ScriptCanvasState::findByTag(std::string_view tag)
{
    for (auto& e : elements) {
        if (e.tag == tag) return &e;
    }
    return nullptr;
}

ScriptElement* ScriptCanvasState::findById(uint64_t id)
{
    for (auto& e : elements) {
        if (e.id == id) return &e;
    }
    return nullptr;
}

namespace {

// Recursive-descent CSS unit arithmetic evaluator supporting "calc(50%w + 10px)", %h, vmin, vmax.
struct CssExprParser {
    std::string_view src;
    size_t pos = 0;
    float cw = 640.0f;
    float ch = 400.0f;

    void skipWs() noexcept
    {
        while (pos < src.size() && std::isspace(static_cast<unsigned char>(src[pos])))
            ++pos;
    }

    float parseExpr() noexcept
    {
        float v = parseTerm();
        while (true) {
            skipWs();
            if (pos < src.size() && (src[pos] == '+' || src[pos] == '-')) {
                const char op = src[pos++];
                const float r = parseTerm();
                v = (op == '+') ? (v + r) : (v - r);
            } else {
                break;
            }
        }
        return v;
    }

    float parseTerm() noexcept
    {
        float v = parseFactor();
        while (true) {
            skipWs();
            if (pos < src.size() && (src[pos] == '*' || src[pos] == '/')) {
                const char op = src[pos++];
                const float r = parseFactor();
                v = (op == '*') ? (v * r) : ((std::abs(r) > 1.0e-6f) ? (v / r) : 0.0f);
            } else {
                break;
            }
        }
        return v;
    }

    float parseFactor() noexcept
    {
        skipWs();
        if (pos >= src.size()) return 0.0f;
        if (src[pos] == '+' || src[pos] == '-') {
            const float sign = (src[pos++] == '-') ? -1.0f : 1.0f;
            return sign * parseFactor();
        }
        if (src.substr(pos).rfind("calc(", 0) == 0) {
            pos += 5;
            const float inner = parseExpr();
            skipWs();
            if (pos < src.size() && src[pos] == ')') ++pos;
            return inner;
        }
        if (src[pos] == '(') {
            ++pos;
            const float inner = parseExpr();
            skipWs();
            if (pos < src.size() && src[pos] == ')') ++pos;
            return inner;
        }
        const size_t start = pos;
        bool hasDigit = false;
        while (pos < src.size() && ((src[pos] >= '0' && src[pos] <= '9') || src[pos] == '.')) {
            hasDigit = true;
            ++pos;
        }
        if (!hasDigit) return 0.0f;
        float num = 0.0f;
        try {
            num = std::stof(std::string(src.substr(start, pos - start)));
        } catch (...) {
            num = 0.0f;
        }
        if (src.substr(pos).rfind("%w", 0) == 0)       { pos += 2; return num * 0.01f * cw; }
        if (src.substr(pos).rfind("%h", 0) == 0)       { pos += 2; return num * 0.01f * ch; }
        if (pos < src.size() && src[pos] == '%')       { ++pos; return num * 0.01f * cw; }
        if (src.substr(pos).rfind("vw", 0) == 0)       { pos += 2; return num * 0.01f * cw; }
        if (src.substr(pos).rfind("vh", 0) == 0)       { pos += 2; return num * 0.01f * ch; }
        if (src.substr(pos).rfind("vmin", 0) == 0)     { pos += 4; return num * 0.01f * std::min(cw, ch); }
        if (src.substr(pos).rfind("vmax", 0) == 0)     { pos += 4; return num * 0.01f * std::max(cw, ch); }
        if (src.substr(pos).rfind("px", 0) == 0)       { pos += 2; }
        return num;
    }
};

std::string stripQuotes(std::string_view s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    if (b - a >= 2 && ((s[a] == '"' && s[b - 1] == '"') || (s[a] == '\'' && s[b - 1] == '\''))) {
        ++a;
        --b;
    }
    return std::string(s.substr(a, b - a));
}

std::vector<std::string> splitArgsTopLevel(std::string_view s)
{
    std::vector<std::string> out;
    int paren = 0;
    bool inStr = false;
    char strCh = 0;
    size_t start = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (inStr) {
            if (c == strCh && (i == 0 || s[i - 1] != '\\')) inStr = false;
            continue;
        }
        if (c == '"' || c == '\'') { inStr = true; strCh = c; continue; }
        if (c == '(' || c == '[' || c == '{') { ++paren; continue; }
        if (c == ')' || c == ']' || c == '}') { paren = std::max(0, paren - 1); continue; }
        if (c == ',' && paren == 0) {
            out.push_back(std::string(s.substr(start, i - start)));
            start = i + 1;
        }
    }
    if (start < s.size())
        out.push_back(std::string(s.substr(start)));
    return out;
}

std::string trim(std::string_view s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

} // namespace

SceneScriptEngine::SceneScriptEngine()
    : jsSandbox_(std::make_unique<QuickJsSceneSandbox>(*this))
{
    for (uint32_t i = 0; i < kMaxScriptCanvases; ++i)
        canvases_[i].canvasIndex1Based = i + 1;
    for (auto& o : outputs_)
        o.store(0.0f, std::memory_order_relaxed);
    inputParams_.fill(0.5f);
    keyStates_.fill(false);
}

SceneScriptEngine::~SceneScriptEngine() = default;

float SceneScriptEngine::evalCssUnit(std::string_view expr, float canvasW, float canvasH)
{
    const std::string unquoted = stripQuotes(expr);
    CssExprParser p{unquoted, 0, canvasW, canvasH};
    return p.parseExpr();
}

ScriptCanvasState& SceneScriptEngine::canvas(uint32_t index1Based)
{
    const uint32_t idx = std::clamp(index1Based, 1u, static_cast<uint32_t>(kMaxScriptCanvases)) - 1u;
    return canvases_[idx];
}

const ScriptCanvasState& SceneScriptEngine::canvas(uint32_t index1Based) const
{
    const uint32_t idx = std::clamp(index1Based, 1u, static_cast<uint32_t>(kMaxScriptCanvases)) - 1u;
    return canvases_[idx];
}

float SceneScriptEngine::readOutput(uint32_t index1Based) const noexcept
{
    if (index1Based == 0 || index1Based > kMaxScriptOutputs) return 0.0f;
    return outputs_[index1Based - 1u].load(std::memory_order_acquire);
}

std::string SceneScriptEngine::lastPrintLog() const { return printLog_; }
std::string SceneScriptEngine::lastError() const { return lastError_; }

void SceneScriptEngine::saveGameSlot(uint32_t slot, std::string key, double value)
{
    gameSlotsStr_[slot].erase(key);
    gameSlotsBool_[slot].erase(key);
    gameSlots_[slot][std::move(key)] = value;
}

double SceneScriptEngine::loadGameSlot(uint32_t slot, std::string_view key, double fallback) const
{
    const auto sit = gameSlots_.find(slot);
    if (sit == gameSlots_.end()) return fallback;
    const auto kit = sit->second.find(std::string(key));
    return (kit != sit->second.end()) ? kit->second : fallback;
}

void SceneScriptEngine::saveGameSlotString(uint32_t slot, std::string key, std::string value)
{
    gameSlots_[slot].erase(key);
    gameSlotsBool_[slot].erase(key);
    gameSlotsStr_[slot][std::move(key)] = std::move(value);
}

std::optional<std::string> SceneScriptEngine::loadGameSlotString(uint32_t slot, std::string_view key) const
{
    const auto sit = gameSlotsStr_.find(slot);
    if (sit == gameSlotsStr_.end()) return std::nullopt;
    const auto kit = sit->second.find(std::string(key));
    return (kit != sit->second.end()) ? std::optional<std::string>(kit->second) : std::nullopt;
}

void SceneScriptEngine::saveGameSlotBool(uint32_t slot, std::string key, bool value)
{
    gameSlots_[slot].erase(key);
    gameSlotsStr_[slot].erase(key);
    gameSlotsBool_[slot][std::move(key)] = value;
}

std::optional<bool> SceneScriptEngine::loadGameSlotBool(uint32_t slot, std::string_view key) const
{
    const auto sit = gameSlotsBool_.find(slot);
    if (sit == gameSlotsBool_.end()) return std::nullopt;
    const auto kit = sit->second.find(std::string(key));
    return (kit != sit->second.end()) ? std::optional<bool>(kit->second) : std::nullopt;
}

void SceneScriptEngine::setSaveFilePath(std::string path)
{
    saveFilePath_ = std::move(path);
    if (!saveFilePath_.empty() && std::filesystem::exists(saveFilePath_))
        (void)loadGameSlotsFromDisk();
}

bool SceneScriptEngine::saveGameSlotsToDisk() const
{
    if (saveFilePath_.empty()) return false;
    std::error_code ec;
    const auto parent = std::filesystem::path(saveFilePath_).parent_path();
    if (!parent.empty())
        std::filesystem::create_directories(parent, ec);

    std::ofstream ofs(saveFilePath_, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;

    auto escapeStr = [](const std::string& in) {
        std::string esc;
        for (char ch : in) {
            if (ch == '\\' || ch == '"') esc.push_back('\\');
            else if (ch == '\n') { esc += "\\n"; continue; }
            esc.push_back(ch);
        }
        return esc;
    };

    std::vector<uint32_t> slotIds;
    for (const auto& [id, _] : gameSlots_) slotIds.push_back(id);
    for (const auto& [id, _] : gameSlotsStr_) slotIds.push_back(id);
    for (const auto& [id, _] : gameSlotsBool_) slotIds.push_back(id);
    std::sort(slotIds.begin(), slotIds.end());
    slotIds.erase(std::unique(slotIds.begin(), slotIds.end()), slotIds.end());

    ofs << "{\n  \"slots\": {\n";
    for (size_t si = 0; si < slotIds.size(); ++si) {
        const uint32_t slotId = slotIds[si];
        ofs << "    \"" << slotId << "\": {";
        size_t ki = 0;
        if (auto it = gameSlots_.find(slotId); it != gameSlots_.end()) {
            for (const auto& [k, v] : it->second) {
                if (ki++ > 0) ofs << ", ";
                ofs << "\"" << escapeStr(k) << "\": " << (std::isfinite(v) ? v : 0.0);
            }
        }
        if (auto it = gameSlotsStr_.find(slotId); it != gameSlotsStr_.end()) {
            for (const auto& [k, v] : it->second) {
                if (ki++ > 0) ofs << ", ";
                ofs << "\"" << escapeStr(k) << "\": \"" << escapeStr(v) << "\"";
            }
        }
        if (auto it = gameSlotsBool_.find(slotId); it != gameSlotsBool_.end()) {
            for (const auto& [k, v] : it->second) {
                if (ki++ > 0) ofs << ", ";
                ofs << "\"" << escapeStr(k) << "\": " << (v ? "true" : "false");
            }
        }
        ofs << "}" << (si + 1 < slotIds.size() ? "," : "") << "\n";
    }
    ofs << "  }\n}\n";
    return ofs.good();
}

bool SceneScriptEngine::loadGameSlotsFromDisk()
{
    if (saveFilePath_.empty()) return false;
    std::ifstream ifs(saveFilePath_, std::ios::binary);
    if (!ifs) return false;
    std::ostringstream ss;
    ss << ifs.rdbuf();
    const std::string text = ss.str();

    std::unordered_map<uint32_t, std::unordered_map<std::string, double>> loadedNum;
    std::unordered_map<uint32_t, std::unordered_map<std::string, std::string>> loadedStr;
    std::unordered_map<uint32_t, std::unordered_map<std::string, bool>> loadedBool;
    size_t p = 0;
    auto skipWs = [&]() {
        while (p < text.size() && std::isspace(static_cast<unsigned char>(text[p]))) ++p;
    };
    auto readQuoted = [&]() -> std::string {
        skipWs();
        if (p >= text.size() || text[p] != '"') return {};
        ++p;
        std::string out;
        while (p < text.size()) {
            const char ch = text[p++];
            if (ch == '\\' && p < text.size()) {
                const char nx = text[p++];
                out.push_back(nx == 'n' ? '\n' : nx);
                continue;
            }
            if (ch == '"') break;
            out.push_back(ch);
        }
        return out;
    };

    const size_t slotsPos = text.find("\"slots\"");
    if (slotsPos == std::string::npos) return false;
    p = text.find('{', slotsPos);
    if (p == std::string::npos) return false;
    ++p;

    while (p < text.size()) {
        skipWs();
        if (p < text.size() && text[p] == '}') break;
        if (p < text.size() && text[p] == ',') { ++p; continue; }
        const std::string slotStr = readQuoted();
        if (slotStr.empty()) break;
        const uint32_t slotId = static_cast<uint32_t>(std::strtoul(slotStr.c_str(), nullptr, 10));
        skipWs();
        if (p < text.size() && text[p] == ':') ++p;
        skipWs();
        if (p >= text.size() || text[p] != '{') break;
        ++p;

        while (p < text.size()) {
            skipWs();
            if (p < text.size() && text[p] == '}') { ++p; break; }
            if (p < text.size() && text[p] == ',') { ++p; continue; }
            const std::string key = readQuoted();
            skipWs();
            if (p < text.size() && text[p] == ':') ++p;
            skipWs();
            if (p < text.size() && text[p] == '"') {
                std::string sval = readQuoted();
                if (!key.empty()) loadedStr[slotId][key] = std::move(sval);
            } else if (text.compare(p, 4, "true") == 0) {
                p += 4;
                if (!key.empty()) loadedBool[slotId][key] = true;
            } else if (text.compare(p, 5, "false") == 0) {
                p += 5;
                if (!key.empty()) loadedBool[slotId][key] = false;
            } else {
                const size_t numStart = p;
                while (p < text.size() && (std::isdigit(static_cast<unsigned char>(text[p]))
                                           || text[p] == '-' || text[p] == '+' || text[p] == '.' || text[p] == 'e' || text[p] == 'E'))
                    ++p;
                if (p > numStart && !key.empty()) {
                    try {
                        loadedNum[slotId][key] = std::stod(text.substr(numStart, p - numStart));
                    } catch (...) {}
                } else {
                    ++p;
                }
            }
        }
    }
    gameSlots_ = std::move(loadedNum);
    gameSlotsStr_ = std::move(loadedStr);
    gameSlotsBool_ = std::move(loadedBool);
    return true;
}

void SceneScriptEngine::setGamepadSnapshot(uint32_t padIndex, const GamepadSnapshot& snap) noexcept
{
    gamepadSnapshots_[padIndex & 3u] = snap;
}

void SceneScriptEngine::queueNoteEvent(uint8_t midiNote, uint8_t velocity, bool noteOn)
{
    const ScriptNoteEvent ev{
        static_cast<uint8_t>(midiNote & 0x7fu),
        static_cast<uint8_t>(velocity & 0x7fu),
        noteOn,
        static_cast<uint8_t>(noteOn ? 0x90u : 0x80u)
    };
    {
        std::lock_guard<std::mutex> lock(noteMutex_);
        if (pendingNotes_.size() < 256u)
            pendingNotes_.push_back(ev);
    }
    const uint32_t w = rtMidiWrite_.load(std::memory_order_relaxed);
    const uint32_t r = rtMidiRead_.load(std::memory_order_acquire);
    if ((w - r) < static_cast<uint32_t>(rtMidiRing_.size())) {
        rtMidiRing_[w & 255u] = ev;
        rtMidiWrite_.store(w + 1u, std::memory_order_release);
    }
}

void SceneScriptEngine::queueMidiCc(uint8_t ccNum, uint8_t value, uint8_t channel)
{
    const ScriptNoteEvent ev{
        static_cast<uint8_t>(ccNum & 0x7fu),
        static_cast<uint8_t>(value & 0x7fu),
        true,
        static_cast<uint8_t>(0xB0u | (channel & 0x0Fu))
    };
    {
        std::lock_guard<std::mutex> lock(noteMutex_);
        if (pendingNotes_.size() < 256u)
            pendingNotes_.push_back(ev);
    }
    const uint32_t w = rtMidiWrite_.load(std::memory_order_relaxed);
    const uint32_t r = rtMidiRead_.load(std::memory_order_acquire);
    if ((w - r) < static_cast<uint32_t>(rtMidiRing_.size())) {
        rtMidiRing_[w & 255u] = ev;
        rtMidiWrite_.store(w + 1u, std::memory_order_release);
    }
}

size_t SceneScriptEngine::drainPendingNotesNoexcept(std::span<ScriptNoteEvent> out) noexcept
{
    const uint32_t w = rtMidiWrite_.load(std::memory_order_acquire);
    uint32_t r = rtMidiRead_.load(std::memory_order_relaxed);
    size_t copied = 0;
    while (r != w && copied < out.size()) {
        out[copied++] = rtMidiRing_[r & 255u];
        ++r;
    }
    rtMidiRead_.store(r, std::memory_order_release);
    return copied;
}

std::vector<ScriptNoteEvent> SceneScriptEngine::drainPendingNotes()
{
    std::lock_guard<std::mutex> lock(noteMutex_);
    std::vector<ScriptNoteEvent> out;
    out.swap(pendingNotes_);
    return out;
}

void SceneScriptEngine::stepTick(float dtSec)
{
    if (jsSandbox_)
        (void)jsSandbox_->dispatchTick(dtSec, 200);
}

bool SceneScriptEngine::dispatchInputEvent(
    std::string_view eventType,
    int keyCode,
    float x,
    float y,
    bool down)
{
    if (!jsSandbox_) return false;
    return jsSandbox_->dispatchInput(eventType, keyCode, x, y, down, 200);
}

bool SceneScriptEngine::dispatchButtonEvent(std::string_view buttonId, bool down, int padIdx)
{
    if (!jsSandbox_) return false;
    return jsSandbox_->dispatchButton(buttonId, down, padIdx, 200);
}

void SceneScriptEngine::setInputParam(uint32_t index1Based, float value) noexcept
{
    if (index1Based >= 1 && index1Based <= 60)
        inputParams_[index1Based - 1u] = value;
}

void SceneScriptEngine::setCvInput(uint32_t idx0Based, float value) noexcept
{
    if (idx0Based < cvInputs_.size())
        cvInputs_[idx0Based].store(value, std::memory_order_relaxed);
}

float SceneScriptEngine::readCvInput(uint32_t idx0Based) const noexcept
{
    return (idx0Based < cvInputs_.size()) ? cvInputs_[idx0Based].load(std::memory_order_relaxed) : 0.0f;
}

void SceneScriptEngine::setAudioSnapshot(float rms, float peak, float timeSec, float beat, float bpm) noexcept
{
    audioRms_ = rms;
    audioPeak_ = peak;
    audioTimeSec_ = timeSec;
    audioBeat_ = beat;
    audioBpm_ = bpm;
}

void SceneScriptEngine::setMouseSnapshot(float normX, float normY, bool down) noexcept
{
    mouseNormX_ = normX;
    mouseNormY_ = normY;
    mouseDown_ = down;
}

void SceneScriptEngine::setKeyDown(uint8_t keyCode, bool down) noexcept
{
    keyStates_[keyCode] = down;
}

bool SceneScriptEngine::dispatchPointerEvent(
    uint32_t canvasIdx1Based,
    uint64_t elemId,
    std::string_view eventName,
    float localX,
    float localY,
    float wheelDelta)
{
    if (!jsSandbox_) return false;
    return jsSandbox_->dispatchEvent(canvasIdx1Based, elemId, eventName, localX, localY, wheelDelta, 200);
}

bool SceneScriptEngine::executeScript(
    std::string_view source,
    double timeSec,
    uint32_t watchdogMs,
    const std::atomic<bool>& abortFlag)
{
    timedOut_.store(false, std::memory_order_release);
    lastError_.clear();
    if (!jsSandbox_)
        jsSandbox_ = std::make_unique<QuickJsSceneSandbox>(*this);

    bool timed = false;
    std::string err;
    const bool ok = jsSandbox_->execute(source, timeSec, watchdogMs, abortFlag, timed, err);
    timedOut_.store(timed, std::memory_order_release);
    if (!err.empty())
        lastError_ = std::move(err);
    return ok;
}

void SceneScriptEngine::stepAnimations(float dtSec, float rms, float mouseX, float mouseY)
{
    audioRms_ = rms;
    mouseNormX_ = mouseX;
    mouseNormY_ = mouseY;

    for (auto& c : canvases_) {
        for (auto& tw : c.animations) {
            if (tw.finished) continue;
            if (!tw.started) {
                tw.started = true;
                if (jsSandbox_)
                    jsSandbox_->dispatchEvent(c.canvasIndex1Based, tw.targetElemId, "animStart", tw.startVal, 0.0f, 0.0f);
            }
            tw.elapsedSec += std::max(0.0f, dtSec);
            const float raw = std::clamp(tw.elapsedSec / std::max(0.001f, tw.durationSec), 0.0f, 1.0f);
            const float eased = evalEasing(tw.easing, raw);
            const float val = tw.startVal + (tw.endVal - tw.startVal) * eased;
            if (auto* el = c.findById(tw.targetElemId)) {
                if (tw.prop == "x") el->x = val;
                else if (tw.prop == "y") el->y = val;
                else if (tw.prop == "w") el->w = val;
                else if (tw.prop == "h") el->h = val;
                else if (tw.prop == "alpha") el->alpha = std::clamp(val, 0.0f, 1.0f);
                else if (tw.prop == "rotation") el->rotationDeg = val;
                else if (tw.prop == "value") el->value = val;
                else if (tw.prop == "reveal") el->revealFrac = std::clamp(val, 0.0f, 1.0f);
            }
            if (jsSandbox_)
                jsSandbox_->dispatchEvent(c.canvasIndex1Based, tw.targetElemId, "animUpdate", eased, val, 0.0f);
            if (raw >= 1.0f) {
                tw.finished = true;
                if (jsSandbox_)
                    jsSandbox_->dispatchEvent(c.canvasIndex1Based, tw.targetElemId, "animDone", val, 1.0f, 0.0f);
            }
        }
        for (const auto& br : c.binds) {
            if (auto* el = c.findById(br.elemId)) {
                float src = 0.0f;
                const auto& sig = br.sourceSignal;
                if (sig == "rms") src = rms;
                else if (sig == "peak") src = audioPeak_;
                else if (sig == "beat") src = std::fmod(std::max(0.0f, audioBeat_), 1.0f);
                else if (sig == "time") src = std::fmod(std::max(0.0f, audioTimeSec_), 1.0f);
                else if (sig == "mouseX") src = mouseX;
                else if (sig == "mouseY") src = mouseY;
                else if (sig == "cv0") src = readCvInput(0);
                else if (sig == "cv1") src = readCvInput(1);
                else if (sig == "cv2") src = readCvInput(2);
                else if (sig == "cv3") src = readCvInput(3);
                else if (sig.size() >= 2 && (sig[0] == 'P' || sig[0] == 'p')) {
                    const int pIdx = std::atoi(sig.c_str() + 1);
                    if (pIdx >= 1 && pIdx <= 60)
                        src = inputParams_[static_cast<size_t>(pIdx - 1)];
                }
                const float mapped = br.minOut + (br.maxOut - br.minOut) * std::clamp(src, 0.0f, 1.0f);
                if (br.prop == "x") el->x = mapped;
                else if (br.prop == "y") el->y = mapped;
                else if (br.prop == "w") el->w = std::max(1.0f, mapped);
                else if (br.prop == "h") el->h = std::max(1.0f, mapped);
                else if (br.prop == "alpha") el->alpha = std::clamp(mapped, 0.0f, 1.0f);
                else if (br.prop == "rotation") el->rotationDeg = mapped;
                else if (br.prop == "radius") el->cornerRadius = std::max(0.0f, mapped);
                else if (br.prop == "value") el->value = mapped;
                else if (br.prop == "scale") el->scale = std::max(0.05f, mapped);
            }
        }
    }
}

} // namespace plugit::core::scene
