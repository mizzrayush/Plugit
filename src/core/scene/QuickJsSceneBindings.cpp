#include "QuickJsInternal.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <vector>

namespace plugit::core::scene {
namespace {

QuickJsSceneSandbox* getSandbox(JSContext* ctx) noexcept
{
    return static_cast<QuickJsSceneSandbox*>(JS_GetContextOpaque(ctx));
}

std::string jsToStdString(JSContext* ctx, JSValueConst v)
{
    if (JS_IsUndefined(v) || JS_IsNull(v)) return {};
    const char* s = JS_ToCString(ctx, v);
    if (s == nullptr) return {};
    std::string out(s);
    JS_FreeCString(ctx, s);
    return out;
}

double jsToNumber(JSContext* ctx, JSValueConst v, double defVal = 0.0) noexcept
{
    double d = defVal;
    if (JS_ToFloat64(ctx, &d, v) != 0 || !std::isfinite(d))
        return defVal;
    return d;
}

uint32_t parseColorVal(JSContext* ctx, JSValueConst v, uint32_t defArgb)
{
    if (JS_IsUndefined(v) || JS_IsNull(v)) return defArgb;
    if (JS_IsNumber(v)) {
        double d = 0.0;
        if (JS_ToFloat64(ctx, &d, v) == 0 && std::isfinite(d) && d >= 0.0)
            return static_cast<uint32_t>(static_cast<uint64_t>(d) & 0xffffffffu);
        return defArgb;
    }
    std::string s = jsToStdString(ctx, v);
    if (s.empty()) return defArgb;
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (s[0] == '#') {
        const std::string hex = s.substr(1);
        char* endPtr = nullptr;
        const unsigned long val = std::strtoul(hex.c_str(), &endPtr, 16);
        if (hex.size() == 6) return 0xff000000u | static_cast<uint32_t>(val);
        if (hex.size() == 8) return static_cast<uint32_t>(val);
        if (hex.size() == 3) {
            const uint32_t r = static_cast<uint32_t>((val >> 8) & 0xfu) * 17u;
            const uint32_t g = static_cast<uint32_t>((val >> 4) & 0xfu) * 17u;
            const uint32_t b = static_cast<uint32_t>(val & 0xfu) * 17u;
            return 0xff000000u | (r << 16) | (g << 8) | b;
        }
    }
    if (s == "red") return 0xffef4444u;
    if (s == "green") return 0xff22c55eu;
    if (s == "blue") return 0xff3b82f6u;
    if (s == "cyan") return 0xff22d3eeu;
    if (s == "amber" || s == "gold" || s == "yellow") return 0xfff59e0bu;
    if (s == "purple" || s == "violet") return 0xffa855f7u;
    if (s == "white") return 0xffffffffu;
    if (s == "black") return 0xff000000u;
    if (s == "transparent" || s == "none") return 0x00000000u;
    return defArgb;
}

float evalCssOrNumber(JSContext* ctx, JSValueConst v, float cw, float ch, float defVal)
{
    if (JS_IsUndefined(v) || JS_IsNull(v)) return defVal;
    if (JS_IsNumber(v)) return static_cast<float>(jsToNumber(ctx, v, defVal));
    const std::string expr = jsToStdString(ctx, v);
    if (expr.empty()) return defVal;
    return SceneScriptEngine::evalCssUnit(expr, cw, ch);
}

uint32_t clampCanvasIdx(JSContext* ctx, JSValueConst v) noexcept
{
    int32_t idx = 1;
    JS_ToInt32(ctx, &idx, v);
    return static_cast<uint32_t>(std::clamp(idx, 1, static_cast<int>(kMaxScriptCanvases)));
}

JSValue js_canvasSize(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 3) return JS_UNDEFINED;
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(clampCanvasIdx(ctx, argv[0]));
    c.width = std::clamp(static_cast<float>(jsToNumber(ctx, argv[1], 640.0)), 64.0f, 4096.0f);
    c.height = std::clamp(static_cast<float>(jsToNumber(ctx, argv[2], 400.0)), 64.0f, 4096.0f);
    return JS_UNDEFINED;
}

JSValue js_canvasBg(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 2) return JS_UNDEFINED;
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(clampCanvasIdx(ctx, argv[0]));
    c.bgArgb = parseColorVal(ctx, argv[1], c.bgArgb);
    return JS_UNDEFINED;
}

JSValue js_canvasClear(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 1) return JS_UNDEFINED;
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(clampCanvasIdx(ctx, argv[0]));
    c.elements.clear();
    c.animations.clear();
    c.binds.clear();
    return JS_UNDEFINED;
}

JSValue js_addElem(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 6) return JS_NewFloat64(ctx, 0.0);

    const uint32_t cIdx = clampCanvasIdx(ctx, argv[0]);
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(cIdx);
    int32_t kindInt = 1;
    JS_ToInt32(ctx, &kindInt, argv[1]);

    ScriptElement el;
    el.id = QuickJsBindingsHelper::allocElemId(sb);
    el.kind = static_cast<ScriptElemKind>(std::clamp(kindInt, 0, static_cast<int>(ScriptElemKind::FrostedPanel)));
    el.x = evalCssOrNumber(ctx, argv[2], c.width, c.height, 0.0f);
    el.y = evalCssOrNumber(ctx, argv[3], c.width, c.height, 0.0f);
    el.w = evalCssOrNumber(ctx, argv[4], c.width, c.height, 80.0f);
    el.h = evalCssOrNumber(ctx, argv[5], c.width, c.height, 40.0f);
    if (argc >= 7)  el.tag = jsToStdString(ctx, argv[6]);
    if (argc >= 8)  el.text = jsToStdString(ctx, argv[7]);
    if (argc >= 9)  el.fillArgb = parseColorVal(ctx, argv[8], el.fillArgb);
    if (argc >= 10) el.strokeArgb = parseColorVal(ctx, argv[9], el.strokeArgb);
    if (argc >= 11 && !JS_IsUndefined(argv[10]))
        el.alpha = std::clamp(static_cast<float>(jsToNumber(ctx, argv[10], 1.0)), 0.0f, 1.0f);
    if (argc >= 12 && !JS_IsUndefined(argv[11]))
        el.cornerRadius = std::max(0.0f, static_cast<float>(jsToNumber(ctx, argv[11], 4.0)));
    if (argc >= 13 && !JS_IsUndefined(argv[12]))
        el.rotationDeg = static_cast<float>(jsToNumber(ctx, argv[12], 0.0));
    if (argc >= 14 && !JS_IsUndefined(argv[13]))
        el.points = std::clamp(static_cast<int>(jsToNumber(ctx, argv[13], 5.0)), 3, 64);
    if (argc >= 15 && !JS_IsUndefined(argv[14]))
        el.value = static_cast<float>(jsToNumber(ctx, argv[14], 0.5));
    if (argc >= 16 && !JS_IsUndefined(argv[15]))
        el.parentId = static_cast<uint64_t>(std::max(0.0, jsToNumber(ctx, argv[15], 0.0)));
    if (argc >= 17 && !JS_IsUndefined(argv[16]))
        el.revealFrac = std::clamp(static_cast<float>(jsToNumber(ctx, argv[16], 1.0)), 0.0f, 1.0f);
    if (argc >= 18 && !JS_IsUndefined(argv[17])) {
        const std::string rf = jsToStdString(ctx, argv[17]);
        if (!rf.empty()) el.revealFrom = rf;
    }
    if (argc >= 19 && !JS_IsUndefined(argv[18]))
        el.startAngleDeg = static_cast<float>(jsToNumber(ctx, argv[18], -135.0));
    if (argc >= 20 && !JS_IsUndefined(argv[19]))
        el.endAngleDeg = static_cast<float>(jsToNumber(ctx, argv[19], 135.0));

    if (el.kind == ScriptElemKind::Tilemap) {
        el.tilemap = std::make_shared<ScriptTilemap>();
        el.tilemap->resize(static_cast<uint32_t>(std::max(1.0f, el.w)), static_cast<uint32_t>(std::max(1.0f, el.h)));
        // Default rendered bounds for tilemap if cols/rows passed cleanly
        el.w = std::max(120.0f, c.width * 0.8f);
        el.h = std::max(80.0f, c.height * 0.8f);
    }

    const uint64_t assigned = el.id;
    c.elements.push_back(std::move(el));
    return JS_NewFloat64(ctx, static_cast<double>(assigned));
}

JSValue js_setElemProp(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 4) return JS_UNDEFINED;
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(clampCanvasIdx(ctx, argv[0]));
    const uint64_t id = static_cast<uint64_t>(std::max(0.0, jsToNumber(ctx, argv[1], 0.0)));
    auto* el = c.findById(id);
    if (!el) return JS_UNDEFINED;

    const std::string prop = jsToStdString(ctx, argv[2]);
    if (prop == "x") el->x = evalCssOrNumber(ctx, argv[3], c.width, c.height, el->x);
    else if (prop == "y") el->y = evalCssOrNumber(ctx, argv[3], c.width, c.height, el->y);
    else if (prop == "w") el->w = evalCssOrNumber(ctx, argv[3], c.width, c.height, el->w);
    else if (prop == "h") el->h = evalCssOrNumber(ctx, argv[3], c.width, c.height, el->h);
    else if (prop == "alpha") el->alpha = std::clamp(static_cast<float>(jsToNumber(ctx, argv[3], el->alpha)), 0.0f, 1.0f);
    else if (prop == "rotation") el->rotationDeg = static_cast<float>(jsToNumber(ctx, argv[3], el->rotationDeg));
    else if (prop == "radius") el->cornerRadius = std::max(0.0f, static_cast<float>(jsToNumber(ctx, argv[3], el->cornerRadius)));
    else if (prop == "value") el->value = static_cast<float>(jsToNumber(ctx, argv[3], el->value));
    else if (prop == "points") el->points = std::clamp(static_cast<int>(jsToNumber(ctx, argv[3], el->points)), 3, 64);
    else if (prop == "reveal") el->revealFrac = std::clamp(static_cast<float>(jsToNumber(ctx, argv[3], el->revealFrac)), 0.0f, 1.0f);
    else if (prop == "revealFrom") el->revealFrom = jsToStdString(ctx, argv[3]);
    else if (prop == "startDeg") el->startAngleDeg = static_cast<float>(jsToNumber(ctx, argv[3], el->startAngleDeg));
    else if (prop == "endDeg") el->endAngleDeg = static_cast<float>(jsToNumber(ctx, argv[3], el->endAngleDeg));
    else if (prop == "fill") el->fillArgb = parseColorVal(ctx, argv[3], el->fillArgb);
    else if (prop == "fillEnd") el->gradientEndArgb = parseColorVal(ctx, argv[3], el->gradientEndArgb);
    else if (prop == "gradAngle") el->gradientAngleDeg = static_cast<float>(jsToNumber(ctx, argv[3], el->gradientAngleDeg));
    else if (prop == "radial") el->radialGradient = (jsToNumber(ctx, argv[3], 0.0) >= 0.5);
    else if (prop == "glow") el->glowRadius = std::clamp(static_cast<float>(jsToNumber(ctx, argv[3], 0.0)), 0.0f, 48.0f);
    else if (prop == "blur") el->blurRadius = std::clamp(static_cast<float>(jsToNumber(ctx, argv[3], 0.0)), 0.0f, 48.0f);
    else if (prop == "polar") el->usePolarHitTest = (jsToNumber(ctx, argv[3], 0.0) >= 0.5);
    else if (prop == "innerR") el->innerRadius = std::max(0.0f, static_cast<float>(jsToNumber(ctx, argv[3], 0.0)));
    else if (prop == "cp1x") el->bezierCp1.x = evalCssOrNumber(ctx, argv[3], c.width, c.height, el->bezierCp1.x);
    else if (prop == "cp1y") el->bezierCp1.y = evalCssOrNumber(ctx, argv[3], c.width, c.height, el->bezierCp1.y);
    else if (prop == "cp2x") el->bezierCp2.x = evalCssOrNumber(ctx, argv[3], c.width, c.height, el->bezierCp2.x);
    else if (prop == "cp2y") el->bezierCp2.y = evalCssOrNumber(ctx, argv[3], c.width, c.height, el->bezierCp2.y);
    else if (prop == "stroke") el->strokeArgb = parseColorVal(ctx, argv[3], el->strokeArgb);
    else if (prop == "text") el->text = jsToStdString(ctx, argv[3]);
    else if (prop == "tag") el->tag = jsToStdString(ctx, argv[3]);
    else if (prop == "parentId") el->parentId = static_cast<uint64_t>(std::max(0.0, jsToNumber(ctx, argv[3], 0.0)));
    return JS_UNDEFINED;
}

JSValue js_getElemProp(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 3) return JS_UNDEFINED;
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(clampCanvasIdx(ctx, argv[0]));
    const uint64_t id = static_cast<uint64_t>(std::max(0.0, jsToNumber(ctx, argv[1], 0.0)));
    const auto* el = c.findById(id);
    if (!el) return JS_UNDEFINED;

    const std::string prop = jsToStdString(ctx, argv[2]);
    if (prop == "x") return JS_NewFloat64(ctx, el->x);
    if (prop == "y") return JS_NewFloat64(ctx, el->y);
    if (prop == "w") return JS_NewFloat64(ctx, el->w);
    if (prop == "h") return JS_NewFloat64(ctx, el->h);
    if (prop == "alpha") return JS_NewFloat64(ctx, el->alpha);
    if (prop == "rotation") return JS_NewFloat64(ctx, el->rotationDeg);
    if (prop == "radius") return JS_NewFloat64(ctx, el->cornerRadius);
    if (prop == "value") return JS_NewFloat64(ctx, el->value);
    if (prop == "points") return JS_NewInt32(ctx, el->points);
    if (prop == "reveal") return JS_NewFloat64(ctx, el->revealFrac);
    if (prop == "startDeg") return JS_NewFloat64(ctx, el->startAngleDeg);
    if (prop == "endDeg") return JS_NewFloat64(ctx, el->endAngleDeg);
    if (prop == "gradAngle") return JS_NewFloat64(ctx, el->gradientAngleDeg);
    if (prop == "glow") return JS_NewFloat64(ctx, el->glowRadius);
    if (prop == "blur") return JS_NewFloat64(ctx, el->blurRadius);
    if (prop == "innerR") return JS_NewFloat64(ctx, el->innerRadius);
    if (prop == "text") return JS_NewStringLen(ctx, el->text.data(), el->text.size());
    if (prop == "tag") return JS_NewStringLen(ctx, el->tag.data(), el->tag.size());
    return JS_UNDEFINED;
}

JSValue js_findByTag(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 2) return JS_NewFloat64(ctx, 0.0);
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(clampCanvasIdx(ctx, argv[0]));
    const std::string tag = jsToStdString(ctx, argv[1]);
    const auto* el = c.findByTag(tag);
    return JS_NewFloat64(ctx, el ? static_cast<double>(el->id) : 0.0);
}

JSValue js_addPolyPoint(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 4) return JS_UNDEFINED;
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(clampCanvasIdx(ctx, argv[0]));
    const uint64_t id = static_cast<uint64_t>(std::max(0.0, jsToNumber(ctx, argv[1], 0.0)));
    if (auto* el = c.findById(id)) {
        el->polyPts.push_back({
            evalCssOrNumber(ctx, argv[2], c.width, c.height, 0.0f),
            evalCssOrNumber(ctx, argv[3], c.width, c.height, 0.0f)
        });
    }
    return JS_UNDEFINED;
}

JSValue js_tileOp(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 3) return JS_UNDEFINED;
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(clampCanvasIdx(ctx, argv[0]));
    const uint64_t id = static_cast<uint64_t>(std::max(0.0, jsToNumber(ctx, argv[1], 0.0)));
    auto* el = c.findById(id);
    if (!el || !el->tilemap) return JS_UNDEFINED;
    const std::string op = jsToStdString(ctx, argv[2]);
    if (op == "resize" && argc >= 5) {
        el->tilemap->resize(static_cast<uint32_t>(std::max(1.0, jsToNumber(ctx, argv[3], 16.0))),
                            static_cast<uint32_t>(std::max(1.0, jsToNumber(ctx, argv[4], 12.0))));
    } else if (op == "set" && argc >= 6) {
        const uint32_t tx = static_cast<uint32_t>(std::max(0.0, jsToNumber(ctx, argv[3], 0.0)));
        const uint32_t ty = static_cast<uint32_t>(std::max(0.0, jsToNumber(ctx, argv[4], 0.0)));
        const int shp = std::clamp(static_cast<int>(jsToNumber(ctx, argv[5], 1.0)), 0, static_cast<int>(TileShape::Checker));
        el->tilemap->setCell(tx, ty, static_cast<TileShape>(shp));
    } else if (op == "autotile") {
        el->tilemap->recomputeAutoTiles();
    }
    return JS_UNDEFINED;
}

EasingKind parseEase(std::string s)
{
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (s == "inquad") return EasingKind::InQuad;
    if (s == "outquad") return EasingKind::OutQuad;
    if (s == "inoutquad") return EasingKind::InOutQuad;
    if (s == "incubic") return EasingKind::InCubic;
    if (s == "outcubic") return EasingKind::OutCubic;
    if (s == "inoutcubic") return EasingKind::InOutCubic;
    if (s == "inquart") return EasingKind::InQuart;
    if (s == "outquart") return EasingKind::OutQuart;
    if (s == "inoutquart") return EasingKind::InOutQuart;
    if (s == "insine") return EasingKind::InSine;
    if (s == "outsine") return EasingKind::OutSine;
    if (s == "inoutsine") return EasingKind::InOutSine;
    if (s == "inexpo") return EasingKind::InExpo;
    if (s == "outexpo") return EasingKind::OutExpo;
    if (s == "inback") return EasingKind::InBack;
    if (s == "outback") return EasingKind::OutBack;
    if (s == "outbounce") return EasingKind::OutBounce;
    return EasingKind::Linear;
}

JSValue js_addAnim(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 6) return JS_UNDEFINED;
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(clampCanvasIdx(ctx, argv[0]));
    if (c.animations.size() >= kMaxScriptAnimations) return JS_UNDEFINED;

    ScriptElement* el = nullptr;
    if (JS_IsNumber(argv[1]))
        el = c.findById(static_cast<uint64_t>(std::max(0.0, jsToNumber(ctx, argv[1], 0.0))));
    else
        el = c.findByTag(jsToStdString(ctx, argv[1]));
    if (!el) return JS_UNDEFINED;

    ScriptTweenAnim tw;
    tw.targetElemId = el->id;
    tw.prop = jsToStdString(ctx, argv[2]);
    if (JS_IsNull(argv[3]) || JS_IsUndefined(argv[3])) {
        if (tw.prop == "x") tw.startVal = el->x;
        else if (tw.prop == "y") tw.startVal = el->y;
        else if (tw.prop == "w") tw.startVal = el->w;
        else if (tw.prop == "h") tw.startVal = el->h;
        else if (tw.prop == "alpha") tw.startVal = el->alpha;
        else if (tw.prop == "rotation") tw.startVal = el->rotationDeg;
        else if (tw.prop == "value") tw.startVal = el->value;
        else if (tw.prop == "reveal") tw.startVal = el->revealFrac;
    } else {
        tw.startVal = static_cast<float>(jsToNumber(ctx, argv[3], 0.0));
    }
    tw.endVal = static_cast<float>(jsToNumber(ctx, argv[4], tw.startVal));
    tw.durationSec = std::max(0.005f, static_cast<float>(jsToNumber(ctx, argv[5], 0.25)));
    if (argc >= 7 && !JS_IsUndefined(argv[6]))
        tw.easing = parseEase(jsToStdString(ctx, argv[6]));
    c.animations.push_back(std::move(tw));
    return JS_UNDEFINED;
}

JSValue js_addBind(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 6) return JS_UNDEFINED;
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(clampCanvasIdx(ctx, argv[0]));
    ScriptBindRule br;
    br.elemId = static_cast<uint64_t>(std::max(0.0, jsToNumber(ctx, argv[1], 0.0)));
    br.prop = jsToStdString(ctx, argv[2]);
    br.sourceSignal = jsToStdString(ctx, argv[3]);
    br.minOut = static_cast<float>(jsToNumber(ctx, argv[4], 0.0));
    br.maxOut = static_cast<float>(jsToNumber(ctx, argv[5], 1.0));
    c.binds.push_back(std::move(br));
    return JS_UNDEFINED;
}

JSValue js_registerCb(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    auto* cbs = sb ? QuickJsBindingsHelper::cbStore(sb) : nullptr;
    if (!cbs || argc < 4 || !JS_IsFunction(ctx, argv[3]))
        return JS_UNDEFINED;
    JsCallbackEntry entry;
    int32_t rawC = 1;
    JS_ToInt32(ctx, &rawC, argv[0]);
    entry.canvasIdx = (rawC == 0) ? 0u : clampCanvasIdx(ctx, argv[0]);
    entry.elemId = static_cast<uint64_t>(std::max(0.0, jsToNumber(ctx, argv[1], 0.0)));
    entry.eventName = jsToStdString(ctx, argv[2]);
    entry.fn = JS_DupValue(ctx, argv[3]);
    cbs->entries.push_back(entry);
    return JS_UNDEFINED;
}

JSValue js_setOut(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 2) return JS_UNDEFINED;
    const int slot = static_cast<int>(jsToNumber(ctx, argv[0], 0.0));
    const float val = static_cast<float>(jsToNumber(ctx, argv[1], 0.0));
    if (slot >= 1 && slot <= static_cast<int>(kMaxScriptOutputs))
        QuickJsBindingsHelper::storeOutput(sb, static_cast<size_t>(slot - 1), val);
    return JS_UNDEFINED;
}

JSValue js_getParam(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 1) return JS_NewFloat64(ctx, 0.0);
    const int slot = static_cast<int>(jsToNumber(ctx, argv[0], 1.0));
    if (slot >= 1 && slot <= 60)
        return JS_NewFloat64(ctx, QuickJsBindingsHelper::inputParam(sb, static_cast<size_t>(slot - 1)));
    return JS_NewFloat64(ctx, 0.0);
}

JSValue js_evalCss(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if (argc < 3) return JS_NewFloat64(ctx, 0.0);
    return JS_NewFloat64(ctx, SceneScriptEngine::evalCssUnit(
        jsToStdString(ctx, argv[0]),
        static_cast<float>(jsToNumber(ctx, argv[1], 640.0)),
        static_cast<float>(jsToNumber(ctx, argv[2], 400.0))));
}

JSValue js_stateGet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 1) return JS_UNDEFINED;
    const std::string key = jsToStdString(ctx, argv[0]);
    const auto& st = QuickJsBindingsHelper::persistentState(sb);
    const auto it = st.find(key);
    return (it != st.end()) ? JS_NewFloat64(ctx, it->second) : JS_UNDEFINED;
}

JSValue js_stateSet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 2) return JS_UNDEFINED;
    const std::string key = jsToStdString(ctx, argv[0]);
    if (JS_IsNumber(argv[1])) {
        QuickJsBindingsHelper::persistentState(sb)[key] = jsToNumber(ctx, argv[1], 0.0);
        QuickJsBindingsHelper::persistentStateJson(sb).erase(key);
    }
    return JS_UNDEFINED;
}

JSValue js_stateJsonGet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 1) return JS_UNDEFINED;
    const std::string key = jsToStdString(ctx, argv[0]);
    const auto& jst = QuickJsBindingsHelper::persistentStateJson(sb);
    const auto it = jst.find(key);
    return (it != jst.end()) ? JS_NewStringLen(ctx, it->second.data(), it->second.size()) : JS_UNDEFINED;
}

JSValue js_stateJsonSet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 2) return JS_UNDEFINED;
    const std::string key = jsToStdString(ctx, argv[0]);
    if (JS_IsUndefined(argv[1]) || JS_IsNull(argv[1])) {
        QuickJsBindingsHelper::persistentStateJson(sb).erase(key);
        QuickJsBindingsHelper::persistentState(sb).erase(key);
    } else {
        QuickJsBindingsHelper::persistentStateJson(sb)[key] = jsToStdString(ctx, argv[1]);
        QuickJsBindingsHelper::persistentState(sb).erase(key);
    }
    return JS_UNDEFINED;
}

JSValue js_slotGet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 2) return JS_UNDEFINED;
    const uint32_t slot = static_cast<uint32_t>(std::max(0.0, jsToNumber(ctx, argv[0], 0.0)));
    const std::string key = jsToStdString(ctx, argv[1]);
    const auto& eng = QuickJsBindingsHelper::eng(sb);
    if (const auto s = eng.loadGameSlotString(slot, key))
        return JS_NewStringLen(ctx, s->data(), s->size());
    if (const auto b = eng.loadGameSlotBool(slot, key))
        return JS_NewBool(ctx, *b);
    const auto& slots = QuickJsBindingsHelper::gameSlots(sb);
    const auto sit = slots.find(slot);
    if (sit != slots.end()) {
        if (const auto kit = sit->second.find(key); kit != sit->second.end())
            return JS_NewFloat64(ctx, kit->second);
    }
    return (argc >= 3) ? JS_DupValue(ctx, argv[2]) : JS_UNDEFINED;
}

JSValue js_slotSet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 3) return JS_UNDEFINED;
    const uint32_t slot = static_cast<uint32_t>(std::max(0.0, jsToNumber(ctx, argv[0], 0.0)));
    const std::string key = jsToStdString(ctx, argv[1]);
    auto& eng = QuickJsBindingsHelper::eng(sb);
    if (JS_IsBool(argv[2])) {
        eng.saveGameSlotBool(slot, key, JS_ToBool(ctx, argv[2]) > 0);
    } else if (JS_IsString(argv[2])) {
        eng.saveGameSlotString(slot, key, jsToStdString(ctx, argv[2]));
    } else if (JS_IsNumber(argv[2])) {
        eng.saveGameSlot(slot, key, jsToNumber(ctx, argv[2], 0.0));
    } else {
        return JS_UNDEFINED;
    }
    if (!eng.saveFilePath().empty())
        (void)eng.saveGameSlotsToDisk();
    return JS_UNDEFINED;
}

JSValue js_slotClear(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 1) return JS_UNDEFINED;
    const uint32_t slot = static_cast<uint32_t>(std::max(0.0, jsToNumber(ctx, argv[0], 0.0)));
    QuickJsBindingsHelper::gameSlots(sb).erase(slot);
    QuickJsBindingsHelper::gameSlotsStr(sb).erase(slot);
    QuickJsBindingsHelper::gameSlotsBool(sb).erase(slot);
    auto& eng = QuickJsBindingsHelper::eng(sb);
    if (!eng.saveFilePath().empty())
        (void)eng.saveGameSlotsToDisk();
    return JS_UNDEFINED;
}

JSValue js_removeElem(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 2) return JS_FALSE;
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(clampCanvasIdx(ctx, argv[0]));
    const uint64_t id = static_cast<uint64_t>(std::max(0.0, jsToNumber(ctx, argv[1], 0.0)));
    auto& elems = c.elements;
    const size_t before = elems.size();
    elems.erase(std::remove_if(elems.begin(), elems.end(), [id](const ScriptElement& e) { return e.id == id; }), elems.end());
    return JS_NewBool(ctx, elems.size() < before);
}

JSValue js_saveFlush(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    auto* sb = getSandbox(ctx);
    if (!sb) return JS_FALSE;
    return JS_NewBool(ctx, QuickJsBindingsHelper::eng(sb).saveGameSlotsToDisk());
}

JSValue js_emitNote(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 1) return JS_UNDEFINED;
    const int n = std::clamp(static_cast<int>(jsToNumber(ctx, argv[0], 60.0)), 0, 127);
    const int v = (argc >= 2) ? std::clamp(static_cast<int>(jsToNumber(ctx, argv[1], 100.0)), 0, 127) : 100;
    QuickJsBindingsHelper::eng(sb).queueNoteEvent(static_cast<uint8_t>(n), static_cast<uint8_t>(v), v > 0);
    return JS_UNDEFINED;
}

JSValue js_emitCc(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 2) return JS_UNDEFINED;
    const int ccNum = std::clamp(static_cast<int>(jsToNumber(ctx, argv[0], 1.0)), 0, 127);
    const int val = std::clamp(static_cast<int>(jsToNumber(ctx, argv[1], 0.0)), 0, 127);
    const int ch = (argc >= 3) ? std::clamp(static_cast<int>(jsToNumber(ctx, argv[2], 0.0)), 0, 15) : 0;
    QuickJsBindingsHelper::eng(sb).queueMidiCc(static_cast<uint8_t>(ccNum), static_cast<uint8_t>(val), static_cast<uint8_t>(ch));
    return JS_UNDEFINED;
}

JSValue js_getGamepad(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    JSValue o = JS_NewObject(ctx);
    if (!sb) return o;
    const size_t pad = static_cast<size_t>(std::clamp(argc >= 1 ? static_cast<int>(jsToNumber(ctx, argv[0], 0.0)) : 0, 0, 3));
    const auto gp = QuickJsBindingsHelper::gamepad(sb, pad);
    JS_SetPropertyStr(ctx, o, "connected", JS_NewBool(ctx, gp.connected));
    JS_SetPropertyStr(ctx, o, "leftX", JS_NewFloat64(ctx, gp.leftX));
    JS_SetPropertyStr(ctx, o, "leftY", JS_NewFloat64(ctx, gp.leftY));
    JS_SetPropertyStr(ctx, o, "rightX", JS_NewFloat64(ctx, gp.rightX));
    JS_SetPropertyStr(ctx, o, "rightY", JS_NewFloat64(ctx, gp.rightY));
    JS_SetPropertyStr(ctx, o, "lt", JS_NewFloat64(ctx, gp.leftTrigger));
    JS_SetPropertyStr(ctx, o, "rt", JS_NewFloat64(ctx, gp.rightTrigger));
    JS_SetPropertyStr(ctx, o, "a", JS_NewBool(ctx, (gp.buttonMask & 1u) != 0));
    JS_SetPropertyStr(ctx, o, "b", JS_NewBool(ctx, (gp.buttonMask & 2u) != 0));
    JS_SetPropertyStr(ctx, o, "buttons", JS_NewInt32(ctx, static_cast<int32_t>(gp.buttonMask)));
    return o;
}

JSValue js_addView3DPrim(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 3) return JS_UNDEFINED;
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(clampCanvasIdx(ctx, argv[0]));
    const uint64_t id = static_cast<uint64_t>(std::max(0.0, jsToNumber(ctx, argv[1], 0.0)));
    if (auto* el = c.findById(id)) {
        ScriptElement::Prim3D pr;
        pr.kind = jsToStdString(ctx, argv[2]);
        if (argc >= 4 && !JS_IsUndefined(argv[3])) pr.x = static_cast<float>(jsToNumber(ctx, argv[3], 0.0));
        if (argc >= 5 && !JS_IsUndefined(argv[4])) pr.y = static_cast<float>(jsToNumber(ctx, argv[4], 0.0));
        if (argc >= 6 && !JS_IsUndefined(argv[5])) pr.z = static_cast<float>(jsToNumber(ctx, argv[5], 0.0));
        if (argc >= 7 && !JS_IsUndefined(argv[6])) pr.r = static_cast<float>(jsToNumber(ctx, argv[6], 0.5));
        if (argc >= 8 && !JS_IsUndefined(argv[7])) pr.metallic = static_cast<float>(jsToNumber(ctx, argv[7], 0.8));
        if (argc >= 9 && !JS_IsUndefined(argv[8])) pr.roughness = static_cast<float>(jsToNumber(ctx, argv[8], 0.25));
        if (argc >= 10 && !JS_IsUndefined(argv[9])) pr.colorArgb = parseColorVal(ctx, argv[9], pr.colorArgb);
        el->scene3dPrims.push_back(std::move(pr));
    }
    return JS_UNDEFINED;
}

JSValue js_clearView3D(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 2) return JS_UNDEFINED;
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(clampCanvasIdx(ctx, argv[0]));
    const uint64_t id = static_cast<uint64_t>(std::max(0.0, jsToNumber(ctx, argv[1], 0.0)));
    if (auto* el = c.findById(id))
        el->scene3dPrims.clear();
    return JS_UNDEFINED;
}

JSValue js_rayView3D(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    JSValue res = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, res, "hit", JS_FALSE);
    JS_SetPropertyStr(ctx, res, "index", JS_NewInt32(ctx, -1));
    JS_SetPropertyStr(ctx, res, "kind", JS_NewString(ctx, ""));
    JS_SetPropertyStr(ctx, res, "t", JS_NewFloat64(ctx, 0.0));
    JS_SetPropertyStr(ctx, res, "x", JS_NewFloat64(ctx, 0.0));
    JS_SetPropertyStr(ctx, res, "y", JS_NewFloat64(ctx, 0.0));
    JS_SetPropertyStr(ctx, res, "z", JS_NewFloat64(ctx, 0.0));

    auto* sb = getSandbox(ctx);
    if (!sb || argc < 4) return res;
    auto& c = QuickJsBindingsHelper::eng(sb).canvas(clampCanvasIdx(ctx, argv[0]));
    const uint64_t id = static_cast<uint64_t>(std::max(0.0, jsToNumber(ctx, argv[1], 0.0)));
    auto* el = c.findById(id);
    if (!el) return res;

    const float nx = static_cast<float>(jsToNumber(ctx, argv[2], 0.5));
    const float ny = static_cast<float>(jsToNumber(ctx, argv[3], 0.5));

    Vec3 camEye{0.0f, 1.6f, 4.5f};
    float fovDeg = 48.0f;
    for (const auto& p : el->scene3dPrims) {
        if (p.kind == "cam") {
            camEye = {p.x, p.y, p.z};
            fovDeg = std::clamp(p.r, 15.0f, 120.0f);
        }
    }
    const Vec3 fwd = (Vec3{0.0f, 0.0f, 0.0f} - camEye).normalized();
    const Vec3 right = Vec3::cross(fwd, Vec3{0.0f, 1.0f, 0.0f}).normalized();
    const Vec3 up = Vec3::cross(right, fwd).normalized();
    const float aspect = std::max(0.1f, el->w / std::max(1.0f, el->h));
    const float tanHalf = std::tan(fovDeg * kDegToRad * 0.5f);
    const float ndcX = (nx * 2.0f - 1.0f) * aspect * tanHalf;
    const float ndcY = (1.0f - ny * 2.0f) * tanHalf;
    const Vec3 rd = (fwd + right * ndcX + up * ndcY).normalized();

    bool bestHit = false;
    float bestT = 1.0e30f;
    int bestIdx = -1;
    std::string bestKind;
    for (size_t i = 0; i < el->scene3dPrims.size(); ++i) {
        const auto& p = el->scene3dPrims[i];
        if (p.kind == "cam" || p.kind == "light") continue;
        const float r = std::max(0.05f, p.r);
        float tHit = -1.0f;
        if (p.kind == "box") {
            float tmin = 0.0f, tmax = 1.0e30f;
            const float bMin[3] = {p.x - r, p.y - r, p.z - r};
            const float bMax[3] = {p.x + r, p.y + r, p.z + r};
            const float ro[3] = {camEye.x, camEye.y, camEye.z};
            const float rdv[3] = {rd.x, rd.y, rd.z};
            bool ok = true;
            for (int a = 0; a < 3; ++a) {
                if (std::abs(rdv[a]) < 1e-6f) {
                    if (ro[a] < bMin[a] || ro[a] > bMax[a]) { ok = false; break; }
                } else {
                    const float inv = 1.0f / rdv[a];
                    float t0 = (bMin[a] - ro[a]) * inv;
                    float t1 = (bMax[a] - ro[a]) * inv;
                    if (t0 > t1) std::swap(t0, t1);
                    tmin = std::max(tmin, t0);
                    tmax = std::min(tmax, t1);
                    if (tmin > tmax) { ok = false; break; }
                }
            }
            if (ok && tmax >= 0.0f) tHit = (tmin >= 0.0f) ? tmin : tmax;
        } else {
            const Vec3 oc = camEye - Vec3{p.x, p.y, p.z};
            const float b = Vec3::dot(oc, rd);
            const float cVal = Vec3::dot(oc, oc) - r * r;
            const float disc = b * b - cVal;
            if (disc >= 0.0f) {
                const float sd = std::sqrt(disc);
                const float t0 = -b - sd;
                const float t1 = -b + sd;
                tHit = (t0 >= 0.0f) ? t0 : ((t1 >= 0.0f) ? t1 : -1.0f);
            }
        }
        if (tHit >= 0.0f && tHit < bestT) {
            bestHit = true;
            bestT = tHit;
            bestIdx = static_cast<int>(i);
            bestKind = p.kind;
        }
    }
    if (bestHit) {
        const Vec3 hp = camEye + rd * bestT;
        JS_SetPropertyStr(ctx, res, "hit", JS_TRUE);
        JS_SetPropertyStr(ctx, res, "index", JS_NewInt32(ctx, bestIdx));
        JS_SetPropertyStr(ctx, res, "kind", JS_NewString(ctx, bestKind.c_str()));
        JS_SetPropertyStr(ctx, res, "t", JS_NewFloat64(ctx, bestT));
        JS_SetPropertyStr(ctx, res, "x", JS_NewFloat64(ctx, hp.x));
        JS_SetPropertyStr(ctx, res, "y", JS_NewFloat64(ctx, hp.y));
        JS_SetPropertyStr(ctx, res, "z", JS_NewFloat64(ctx, hp.z));
    }
    return res;
}

JSValue js_log(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb) return JS_UNDEFINED;
    auto& logStr = QuickJsBindingsHelper::printLog(sb);
    if (!logStr.empty()) logStr += "\n";
    for (int i = 0; i < argc; ++i) {
        if (i > 0) logStr += " ";
        logStr += jsToStdString(ctx, argv[i]);
    }
    return JS_UNDEFINED;
}

JSValue js_getTelemetry(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    auto* sb = getSandbox(ctx);
    JSValue o = JS_NewObject(ctx);
    if (!sb) return o;
    JS_SetPropertyStr(ctx, o, "rms", JS_NewFloat64(ctx, QuickJsBindingsHelper::audioRms(sb)));
    JS_SetPropertyStr(ctx, o, "peak", JS_NewFloat64(ctx, QuickJsBindingsHelper::audioPeak(sb)));
    JS_SetPropertyStr(ctx, o, "time", JS_NewFloat64(ctx, QuickJsBindingsHelper::audioTime(sb)));
    JS_SetPropertyStr(ctx, o, "beat", JS_NewFloat64(ctx, QuickJsBindingsHelper::audioBeat(sb)));
    JS_SetPropertyStr(ctx, o, "bpm", JS_NewFloat64(ctx, QuickJsBindingsHelper::audioBpm(sb)));
    JS_SetPropertyStr(ctx, o, "mouseX", JS_NewFloat64(ctx, QuickJsBindingsHelper::mouseX(sb)));
    JS_SetPropertyStr(ctx, o, "mouseY", JS_NewFloat64(ctx, QuickJsBindingsHelper::mouseY(sb)));
    JS_SetPropertyStr(ctx, o, "mouseDown", JS_NewBool(ctx, QuickJsBindingsHelper::mouseDown(sb)));
    return o;
}

JSValue js_isKeyDown(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    auto* sb = getSandbox(ctx);
    if (!sb || argc < 1) return JS_FALSE;
    if (JS_IsNumber(argv[0])) {
        const int code = static_cast<int>(jsToNumber(ctx, argv[0], 0.0));
        return (code >= 0 && code < 256)
            ? JS_NewBool(ctx, QuickJsBindingsHelper::keyDown(sb, static_cast<size_t>(code)))
            : JS_FALSE;
    }
    const std::string k = jsToStdString(ctx, argv[0]);
    auto checkPair = [&](int c1, int c2) {
        return QuickJsBindingsHelper::keyDown(sb, static_cast<size_t>(c1))
            || QuickJsBindingsHelper::keyDown(sb, static_cast<size_t>(c2));
    };
    if (k == "Left" || k == "ArrowLeft")   return JS_NewBool(ctx, checkPair(0x81, 37));
    if (k == "Right" || k == "ArrowRight") return JS_NewBool(ctx, checkPair(0x82, 39));
    if (k == "Up" || k == "ArrowUp")       return JS_NewBool(ctx, checkPair(0x83, 38));
    if (k == "Down" || k == "ArrowDown")   return JS_NewBool(ctx, checkPair(0x84, 40));
    if (k == "Space" || k == " ")          return JS_NewBool(ctx, QuickJsBindingsHelper::keyDown(sb, 32));
    if (k == "Enter" || k == "Return")     return JS_NewBool(ctx, QuickJsBindingsHelper::keyDown(sb, 13));
    if (k == "Escape" || k == "Esc")       return JS_NewBool(ctx, QuickJsBindingsHelper::keyDown(sb, 27));
    if (k.size() == 1) {
        const int uc = static_cast<unsigned char>(std::toupper(static_cast<unsigned char>(k[0])));
        const int lc = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(k[0])));
        return JS_NewBool(ctx, checkPair(uc, lc));
    }
    return JS_FALSE;
}

} // namespace

void QuickJsBindingsHelper::registerHostBindings(QuickJsSceneSandbox&, JSContext* ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue host = JS_NewObject(ctx);

    auto bindFn = [&](const char* name, JSCFunction* fn, int minArgs) {
        JS_SetPropertyStr(ctx, host, name, JS_NewCFunction(ctx, fn, name, minArgs));
    };

    bindFn("canvasSize",  &js_canvasSize, 3);
    bindFn("canvasBg",    &js_canvasBg, 2);
    bindFn("canvasClear", &js_canvasClear, 1);
    bindFn("addElem",     &js_addElem, 6);
    bindFn("setElemProp", &js_setElemProp, 4);
    bindFn("getElemProp", &js_getElemProp, 3);
    bindFn("findByTag",   &js_findByTag, 2);
    bindFn("addPolyPoint",&js_addPolyPoint, 4);
    bindFn("tileOp",      &js_tileOp, 3);
    bindFn("addAnim",     &js_addAnim, 6);
    bindFn("addBind",     &js_addBind, 6);
    bindFn("registerCb",  &js_registerCb, 4);
    bindFn("setOut",      &js_setOut, 2);
    bindFn("getParam",    &js_getParam, 1);
    bindFn("evalCss",     &js_evalCss, 3);
    bindFn("stateGet",    &js_stateGet, 1);
    bindFn("stateSet",    &js_stateSet, 2);
    bindFn("stateJsonGet", &js_stateJsonGet, 1);
    bindFn("stateJsonSet", &js_stateJsonSet, 2);
    bindFn("slotGet",     &js_slotGet, 2);
    bindFn("slotSet",     &js_slotSet, 3);
    bindFn("slotClear",   &js_slotClear, 1);
    bindFn("saveFlush",   &js_saveFlush, 0);
    bindFn("emitNote",    &js_emitNote, 1);
    bindFn("emitCc",      &js_emitCc, 2);
    bindFn("getGamepad",  &js_getGamepad, 1);
    bindFn("addView3DPrim",&js_addView3DPrim, 3);
    bindFn("clearView3D", &js_clearView3D, 2);
    bindFn("rayView3D",   &js_rayView3D, 4);
    bindFn("removeElem",  &js_removeElem, 2);
    bindFn("log",         &js_log, 1);
    bindFn("getTelemetry",&js_getTelemetry, 0);
    bindFn("isKeyDown",   &js_isKeyDown, 1);

    JS_SetPropertyStr(ctx, global, "__plugitHost", host);
    JS_FreeValue(ctx, global);
}

void QuickJsBindingsHelper::installJsApiBootstrap(QuickJsSceneSandbox&, JSContext* ctx)
{
    static constexpr const char kBootstrapJs[] = R"JS(
(function(h) {
    const KIND = {
        group: 0, rect: 1, circle: 2, polyline: 3, triangle: 4, star: 5,
        ngon: 6, text: 7, image: 8, meter: 9, steps: 10, select: 11,
        tilemap: 12, view3d: 13, arc: 14, polygon: 15, knob: 16, slider: 17,
        bezier: 18, frosted: 19
    };

    function makeElem(cIdx, id) {
        const api = {
            id: id,
            pos(x, y) { h.setElemProp(cIdx, id, "x", x); h.setElemProp(cIdx, id, "y", y); return proxy; },
            size(w, hVal) { h.setElemProp(cIdx, id, "w", w); h.setElemProp(cIdx, id, "h", hVal); return proxy; },
            fill(col) { h.setElemProp(cIdx, id, "fill", col); return proxy; },
            stroke(col) { h.setElemProp(cIdx, id, "stroke", col); return proxy; },
            alpha(a) { h.setElemProp(cIdx, id, "alpha", a); return proxy; },
            radius(r) { h.setElemProp(cIdx, id, "radius", r); return proxy; },
            rot(d) { h.setElemProp(cIdx, id, "rotation", d); return proxy; },
            value(v) { h.setElemProp(cIdx, id, "value", v); return proxy; },
            text(t) { h.setElemProp(cIdx, id, "text", String(t)); return proxy; },
            reveal(frac, dir) {
                h.setElemProp(cIdx, id, "reveal", frac);
                if (dir !== undefined) h.setElemProp(cIdx, id, "revealFrom", String(dir));
                return proxy;
            },
            resize(cols, rows) { h.tileOp(cIdx, id, "resize", cols, rows); return proxy; },
            set(a, b, sh) {
                if (a !== null && typeof a === "object") {
                    for (const k of Object.keys(a)) {
                        if (k === "pts" && Array.isArray(a.pts)) {
                            for (let i = 0; i < a.pts.length; ++i)
                                h.addPolyPoint(cIdx, id, a.pts[i][0], a.pts[i][1]);
                        } else {
                            h.setElemProp(cIdx, id, k, a[k]);
                        }
                    }
                    return proxy;
                }
                h.tileOp(cIdx, id, "set", a, b, sh);
                return proxy;
            },
            remove() { return h.removeElem(cIdx, id); },
            setTile(tx, ty, shape) { h.tileOp(cIdx, id, "set", tx, ty, shape); return proxy; },
            autotile() { h.tileOp(cIdx, id, "autotile"); return proxy; },
            animate(prop, endVal, dur, ease) {
                h.addAnim(cIdx, id, String(prop), null, endVal, dur || 0.25, ease || "outCubic");
                return proxy;
            },
            bind(prop, sig, lo, hi) {
                h.addBind(cIdx, id, String(prop), String(sig), lo !== undefined ? lo : 0, hi !== undefined ? hi : 1);
                return proxy;
            },
            on(evt, fn) {
                h.registerCb(cIdx, id, String(evt), fn);
                return proxy;
            },
            sphere(o) { o = o || {}; h.addView3DPrim(cIdx, id, "sphere", o.x, o.y, o.z, o.r, o.metal, o.rough, o.color); return proxy; },
            box(o)    { o = o || {}; h.addView3DPrim(cIdx, id, "box",    o.x, o.y, o.z, o.r, o.metal, o.rough, o.color); return proxy; },
            cone(o)   { o = o || {}; h.addView3DPrim(cIdx, id, "cone",   o.x, o.y, o.z, o.r, o.metal, o.rough, o.color); return proxy; },
            torus(o)  { o = o || {}; h.addView3DPrim(cIdx, id, "torus",  o.x, o.y, o.z, o.r, o.metal, o.rough, o.color); return proxy; },
            light(o)  { o = o || {}; h.addView3DPrim(cIdx, id, "light",  o.x, o.y, o.z, o.intensity, o.metal, o.rough, o.color); return proxy; },
            cam(o)    { o = o || {}; h.addView3DPrim(cIdx, id, "cam",    o.x, o.y, o.z, o.fov, o.metal, o.rough, o.color); return proxy; },
            clear3d() { h.clearView3D(cIdx, id); return proxy; },
            ray(nx, ny) { return h.rayView3D(cIdx, id, nx, ny); }
        };
        const proxy = new Proxy(api, {
            get(target, prop) {
                if (prop in target) return target[prop];
                if (typeof prop === "string") return h.getElemProp(cIdx, id, prop);
                return undefined;
            },
            set(target, prop, val) {
                if (typeof prop === "string") {
                    h.setElemProp(cIdx, id, prop, val);
                    return true;
                }
                target[prop] = val;
                return true;
            }
        });
        return proxy;
    }

    function createShape(cIdx, kind, a0, a1, a2, a3, a4, a5) {
        if (a0 !== null && typeof a0 === "object" && !Array.isArray(a0)) {
            const o = a0;
            const id = h.addElem(
                cIdx, kind,
                o.x !== undefined ? o.x : 0,
                o.y !== undefined ? o.y : 0,
                o.w !== undefined ? o.w : (o.cols !== undefined ? o.cols : 80),
                o.h !== undefined ? o.h : (o.rows !== undefined ? o.rows : 40),
                o.tag || o.id || "", o.text || "",
                o.fill, o.stroke, o.alpha, o.radius, o.rotation, o.points, o.value, o.parentId, o.reveal, o.revealFrom,
                o.startDeg, o.endDeg
            );
            if (Array.isArray(o.pts)) {
                for (let i = 0; i < o.pts.length; ++i)
                    h.addPolyPoint(cIdx, id, o.pts[i][0], o.pts[i][1]);
            }
            if (o.fillEnd !== undefined) h.setElemProp(cIdx, id, "fillEnd", o.fillEnd);
            if (o.gradAngle !== undefined) h.setElemProp(cIdx, id, "gradAngle", o.gradAngle);
            if (o.radial !== undefined) h.setElemProp(cIdx, id, "radial", o.radial ? 1 : 0);
            if (o.glow !== undefined) h.setElemProp(cIdx, id, "glow", o.glow);
            if (o.blur !== undefined) h.setElemProp(cIdx, id, "blur", o.blur);
            if (o.polar !== undefined) h.setElemProp(cIdx, id, "polar", o.polar ? 1 : 0);
            if (o.innerR !== undefined) h.setElemProp(cIdx, id, "innerR", o.innerR);
            if (o.cp1x !== undefined) h.setElemProp(cIdx, id, "cp1x", o.cp1x);
            if (o.cp1y !== undefined) h.setElemProp(cIdx, id, "cp1y", o.cp1y);
            if (o.cp2x !== undefined) h.setElemProp(cIdx, id, "cp2x", o.cp2x);
            if (o.cp2y !== undefined) h.setElemProp(cIdx, id, "cp2y", o.cp2y);
            return makeElem(cIdx, id);
        }
        if (kind === KIND.tilemap) {
            if (a3 !== undefined) {
                const cols = typeof a2 === "number" ? a2 : 16;
                const rows = typeof a3 === "number" ? a3 : 12;
                const ts = typeof a4 === "number" ? a4 : 24;
                const id = h.addElem(cIdx, kind, a0, a1, cols * ts, rows * ts, "");
                h.tileOp(cIdx, id, "resize", cols, rows);
                return makeElem(cIdx, id);
            }
            const id = h.addElem(cIdx, kind, 0, 0, a0 !== undefined ? a0 : 16, a1 !== undefined ? a1 : 12, a2 || "");
            return makeElem(cIdx, id);
        }
        if (kind === KIND.circle && typeof a2 === "number" && (a3 === undefined || typeof a3 === "string") && a4 === undefined) {
            const r = a2;
            const id = h.addElem(cIdx, kind, a0 - r, a1 - r, r * 2, r * 2, a3 ? String(a3) : "", "");
            return makeElem(cIdx, id);
        }
        if (kind === KIND.star && typeof a2 === "number") {
            const r = a2;
            const tag = typeof a5 === "string" ? a5 : (typeof a4 === "string" ? a4 : "");
            const pts = typeof a3 === "number" ? a3 : 5;
            const id = h.addElem(cIdx, kind, a0 - r, a1 - r, r * 2, r * 2, tag, "", undefined, undefined, undefined, undefined, undefined, pts);
            return makeElem(cIdx, id);
        }
        const id = h.addElem(
            cIdx, kind,
            a0 !== undefined ? a0 : 0,
            a1 !== undefined ? a1 : 0,
            a2 !== undefined ? a2 : 80,
            a3 !== undefined ? a3 : 40,
            a4 !== undefined ? String(a4) : "",
            (kind === KIND.text && a0 !== undefined && typeof a2 === "string" && (a4 === undefined || typeof a3 === "number")) ? a2 : ""
        );
        return makeElem(cIdx, id);
    }

    function makeCanvas(idx) {
        const cIdx = Math.max(1, Math.min(8, (idx | 0) || 1));
        return {
            index: cIdx,
            size(w, hVal) { h.canvasSize(cIdx, w, hVal); return this; },
            bg(col) { h.canvasBg(cIdx, col); return this; },
            background(col) { h.canvasBg(cIdx, col); return this; },
            clear() { h.canvasClear(cIdx); return this; },
            group(a0, a1, a2, a3, a4)    { return createShape(cIdx, KIND.group, a0, a1, a2, a3, a4); },
            rect(a0, a1, a2, a3, a4)     { return createShape(cIdx, KIND.rect, a0, a1, a2, a3, a4); },
            circle(a0, a1, a2, a3, a4)   { return createShape(cIdx, KIND.circle, a0, a1, a2, a3, a4); },
            arc(a0, a1, a2, a3, a4, a5)  {
                if (a0 !== null && typeof a0 === "object") return createShape(cIdx, KIND.arc, a0);
                const r = typeof a2 === "number" ? a2 : 24;
                const tag = typeof a5 === "string" ? a5 : "";
                const id = h.addElem(cIdx, KIND.arc, (a0 || 0) - r, (a1 || 0) - r, r * 2, r * 2, tag, "",
                    undefined, undefined, undefined, undefined, undefined, undefined, undefined, undefined, undefined, undefined,
                    typeof a3 === "number" ? a3 : -135, typeof a4 === "number" ? a4 : 135);
                return makeElem(cIdx, id);
            },
            polyline(a0, a1, a2, a3, a4) { return createShape(cIdx, KIND.polyline, a0, a1, a2, a3, a4); },
            line(x1, y1, x2, y2, tag) {
                if (x1 !== null && typeof x1 === "object") return createShape(cIdx, KIND.polyline, x1);
                const el = createShape(cIdx, KIND.polyline, { x: x1, y: y1, w: Math.abs(x2 - x1) || 1, h: Math.abs(y2 - y1) || 1, pts: [[x1, y1], [x2, y2]], tag: tag || "" });
                return el;
            },
            polygon(pts, tag, fill) {
                if (pts !== null && typeof pts === "object" && !Array.isArray(pts)) return createShape(cIdx, KIND.polygon, pts);
                return createShape(cIdx, KIND.polygon, { pts: Array.isArray(pts) ? pts : [], tag: tag || "", fill: fill });
            },
            bezier(x1, y1, cx1, cy1, cx2, cy2, x2, y2, tag) {
                if (x1 !== null && typeof x1 === "object") return createShape(cIdx, KIND.bezier, x1);
                return createShape(cIdx, KIND.bezier, {
                    x: Math.min(x1, x2), y: Math.min(y1, y2),
                    w: Math.max(2, Math.abs(x2 - x1)), h: Math.max(2, Math.abs(y2 - y1)),
                    cp1x: cx1, cp1y: cy1, cp2x: cx2, cp2y: cy2,
                    pts: [[x1, y1], [x2, y2]], tag: tag || ""
                });
            },
            frosted(a0, a1, a2, a3, a4) { return createShape(cIdx, KIND.frosted, a0, a1, a2, a3, a4); },
            knob(a0, a1, a2, a3, a4) {
                if (a0 !== null && typeof a0 === "object") return createShape(cIdx, KIND.knob, a0);
                const sz = typeof a2 === "number" ? a2 : 64;
                return createShape(cIdx, KIND.knob, { x: a0 || 0, y: a1 || 0, w: sz, h: sz + 16, value: typeof a3 === "number" ? a3 : 0.5, tag: a4 || "", text: a4 || "" });
            },
            slider(a0, a1, a2, a3, a4, a5) {
                if (a0 !== null && typeof a0 === "object") return createShape(cIdx, KIND.slider, a0);
                return createShape(cIdx, KIND.slider, { x: a0 || 0, y: a1 || 0, w: a2 || 120, h: a3 || 28, value: typeof a4 === "number" ? a4 : 0.5, tag: a5 || "", text: a5 || "" });
            },
            triangle(a0, a1, a2, a3, a4) { return createShape(cIdx, KIND.triangle, a0, a1, a2, a3, a4); },
            star(a0, a1, a2, a3, a4, a5) { return createShape(cIdx, KIND.star, a0, a1, a2, a3, a4, a5); },
            ngon(a0, a1, a2, a3, a4)     { return createShape(cIdx, KIND.ngon, a0, a1, a2, a3, a4); },
            text(a0, a1, a2, a3, a4)     { return createShape(cIdx, KIND.text, a0, a1, a2, a3, a4); },
            image(a0, a1, a2, a3, a4)    { return createShape(cIdx, KIND.image, a0, a1, a2, a3, a4); },
            meter(a0, a1, a2, a3, a4)    { return createShape(cIdx, KIND.meter, a0, a1, a2, a3, a4); },
            steps(a0, a1, a2, a3, a4)    { return createShape(cIdx, KIND.steps, a0, a1, a2, a3, a4); },
            select(a0, a1, a2, a3, a4)   { return createShape(cIdx, KIND.select, a0, a1, a2, a3, a4); },
            tilemap(a0, a1, a2, a3, a4)  { return createShape(cIdx, KIND.tilemap, a0, a1, a2, a3, a4); },
            view3d(a0, a1, a2, a3, a4)   { return createShape(cIdx, KIND.view3d, a0, a1, a2, a3, a4); },
            find(tag) {
                const id = h.findByTag(cIdx, String(tag));
                return id > 0 ? makeElem(cIdx, id) : null;
            },
            animate(target, prop, startV, endV, dur, ease) {
                const tid = (target && typeof target === "object" && target.id !== undefined) ? target.id : target;
                h.addAnim(cIdx, tid, String(prop), startV, endV, dur || 0.25, ease || "outCubic");
                return this;
            },
            bind(elemOrTag, prop, sig, lo, hi) {
                const id = (elemOrTag && elemOrTag.id) ? elemOrTag.id : h.findByTag(cIdx, String(elemOrTag));
                if (id > 0) h.addBind(cIdx, id, String(prop), String(sig), lo !== undefined ? lo : 0, hi !== undefined ? hi : 1);
                return this;
            }
        };
    }

    globalThis.canvas = function(idx) {
        const handle = makeCanvas(idx || 1);
        globalThis.c = handle;
        return handle;
    };
    globalThis.scene = globalThis.canvas;
    globalThis.c = makeCanvas(1);

    globalThis.out = function(slot, val) { h.setOut(slot, val); };
    globalThis.param = function(slot) { return h.getParam(slot); };
    globalThis.cv = function(slot, val) {
        if (val === undefined) return h.getParam(slot);
        h.setOut(slot, val);
        return val;
    };
    globalThis.note = function(midiNote, vel) { h.emitNote(midiNote, vel !== undefined ? vel : 100); };
    globalThis.noteOn = function(midiNote, vel) { h.emitNote(midiNote, vel !== undefined ? vel : 100); };
    globalThis.noteOff = function(midiNote) { h.emitNote(midiNote, 0); };
    globalThis.cc = function(ccNum, val, ch) { h.emitCc(ccNum, val, ch !== undefined ? ch : 0); };
    globalThis.gamepad = function(idx) { return h.getGamepad(idx || 0); };
    globalThis.onStart = function(fn) { h.registerCb(0, 0, "__start", fn); };
    globalThis.onStart.__plugitRegistrar = true;
    globalThis.onTick = function(fn) { h.registerCb(0, 0, "__tick", fn); };
    globalThis.onTick.__plugitRegistrar = true;
    globalThis.onInput = function(fn) { h.registerCb(0, 0, "__input", fn); };
    globalThis.onInput.__plugitRegistrar = true;
    globalThis.onKey = function(fn) { h.registerCb(0, 0, "__key", fn); };
    globalThis.onKey.__plugitRegistrar = true;
    globalThis.onButton = function(fn) { h.registerCb(0, 0, "__button", fn); };
    globalThis.onButton.__plugitRegistrar = true;
    globalThis.css = function(expr, w, hVal) {
        return h.evalCss(String(expr), w !== undefined ? w : 640, hVal !== undefined ? hVal : 400);
    };
    globalThis.print = function() { h.log.apply(null, arguments); };
    globalThis.console = { log: globalThis.print, warn: globalThis.print, error: globalThis.print };
    globalThis.time = function() { return typeof __plugitTimeSec === "number" ? __plugitTimeSec : h.getTelemetry().time; };
    globalThis.now = globalThis.time;
    globalThis.transport = function() {
        const t = h.getTelemetry();
        return { playing: t.bpm > 0, bpm: t.bpm, beat: t.beat, time: globalThis.time() };
    };

    const stateShadow = Object.create(null);
    globalThis.state = new Proxy(stateShadow, {
        get(t, prop) {
            if (typeof prop === "string") {
                const nv = h.stateGet(prop);
                if (nv !== undefined) return nv;
                const jv = h.stateJsonGet(prop);
                if (jv !== undefined) {
                    try { return JSON.parse(jv); } catch (_) { return jv; }
                }
            }
            return t[prop];
        },
        set(t, prop, val) {
            t[prop] = val;
            if (typeof prop === "string") {
                if (typeof val === "number")
                    h.stateSet(prop, val);
                else if (val === undefined)
                    h.stateJsonSet(prop, undefined);
                else {
                    try { h.stateJsonSet(prop, JSON.stringify(val)); } catch (_) {}
                }
            }
            return true;
        }
    });

    const slotShadows = Object.create(null);
    function makeSlotProxy(slotIdx) {
        const sIdx = Math.max(0, slotIdx | 0);
        if (!slotShadows[sIdx]) slotShadows[sIdx] = Object.create(null);
        const store = slotShadows[sIdx];
        const methods = {
            get(k, fallback) {
                const nv = h.slotGet(sIdx, String(k), undefined);
                if (nv !== undefined) return nv;
                return (k in store) ? store[k] : fallback;
            },
            set(k, v) {
                store[String(k)] = v;
                if (typeof v === "number" || typeof v === "boolean" || typeof v === "string")
                    h.slotSet(sIdx, String(k), v);
                return v;
            },
            clear() {
                for (const k of Object.keys(store)) delete store[k];
                h.slotClear(sIdx);
            },
            flush() { return h.saveFlush(); },
            toJson() { return JSON.stringify(store); },
            fromJson(s) {
                const parsed = JSON.parse(String(s));
                if (parsed && typeof parsed === "object") {
                    for (const k of Object.keys(parsed)) methods.set(k, parsed[k]);
                }
            }
        };
        return new Proxy(methods, {
            get(target, prop) {
                if (prop in target) return target[prop];
                if (typeof prop === "string") return methods.get(prop, undefined);
                return undefined;
            },
            set(target, prop, val) {
                if (typeof prop === "string") { methods.set(prop, val); return true; }
                target[prop] = val;
                return true;
            }
        });
    }
    globalThis.save = {
        game() {
            return { slot(idx) { return makeSlotProxy(idx); } };
        }
    };

    Object.defineProperty(globalThis, "audio", { get() { return h.getTelemetry(); }, configurable: false });
    Object.defineProperty(globalThis, "mouse", {
        get() { const t = h.getTelemetry(); return { x: t.mouseX, y: t.mouseY, down: t.mouseDown }; },
        configurable: false
    });
    globalThis.key = { down(k) { return h.isKeyDown(k); } };
})(__plugitHost);
delete globalThis.__plugitHost;
)JS";

    JSValue r = JS_Eval(ctx, kBootstrapJs, sizeof(kBootstrapJs) - 1, "plugit_bootstrap.js", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(r)) {
        JSValue ex = JS_GetException(ctx);
        JS_FreeValue(ctx, ex);
    }
    JS_FreeValue(ctx, r);
}

} // namespace plugit::core::scene
