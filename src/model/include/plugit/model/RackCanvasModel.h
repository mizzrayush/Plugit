#pragma once
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace plugit::model {

struct RackModuleJack {
    std::string id;
    std::string name;
    uint8_t signalType = 0; // 0=Audio, 1=CV, 2=Midi, 3=Data
    bool isOutput = false;
    float relX = 0.5f;
    float relY = 0.84f;
};

struct RackModuleInstance {
    uint64_t id = 0;
    std::string moduleTypeId;
    std::string title;
    std::string category{"Module"};
    int row = 0;
    int colHp = 0;
    int widthHp = 10;
    uint32_t panelColor = 0xff16202cu;
    uint32_t accentColor = 0xff22d3eeu;
    uint64_t backingNodeId = 0;
    std::vector<RackModuleJack> jacks;
    std::unordered_map<std::string, float> params;
    bool missing = false;
    std::string packagedModulePath;
    std::string factorySpecId;
};

struct RackCableModel {
    uint64_t id = 0;
    uint64_t srcModuleId = 0;
    std::string srcJackId;
    uint64_t dstModuleId = 0;
    std::string dstJackId;
    uint8_t signalType = 0;
    uint32_t colour = 0xffd8b65au;
};

struct RackCanvasState {
    int rows = 2;
    int hpPerRow = 64;
    float rowHeightPx = 148.0f;
    float railGapPx = 10.0f;
    float pxPerHp = 12.0f;
    float panX = 0.0f;
    float panY = 0.0f;
    float zoom = 1.0f;
    float minZoom = 0.35f;
    float maxZoom = 2.5f;
    bool snapToHp = true;
    bool autoPushOverlap = true;
    float cableAlpha = 0.82f;
    float cableDroop = 0.35f;
    float cableThickness = 2.4f;
    bool showToolbar = true;
    bool allowPerformAdd = true;
    bool allowPerformMove = true;
    bool allowPerformRemove = true;
    uint64_t nextModuleId = 1;
    uint64_t nextCableId = 1;
    std::vector<RackModuleInstance> modules;
    std::vector<RackCableModel> cables;

    [[nodiscard]] RackModuleInstance* findModule(uint64_t modId) noexcept
    {
        for (auto& m : modules) {
            if (m.id == modId) return &m;
        }
        return nullptr;
    }

    [[nodiscard]] const RackModuleInstance* findModule(uint64_t modId) const noexcept
    {
        for (const auto& m : modules) {
            if (m.id == modId) return &m;
        }
        return nullptr;
    }

    void resolveHorizontalOverlap(uint64_t movedId) noexcept
    {
        auto* moved = findModule(movedId);
        if (!moved) return;
        moved->row = std::clamp(moved->row, 0, std::max(0, rows - 1));
        moved->widthHp = std::max(4, moved->widthHp);
        moved->colHp = std::clamp(moved->colHp, 0, std::max(0, hpPerRow - moved->widthHp));

        std::vector<RackModuleInstance*> sameRow;
        for (auto& m : modules) {
            if (m.row == moved->row && m.id != movedId)
                sameRow.push_back(&m);
        }
        std::sort(sameRow.begin(), sameRow.end(), [](const auto* a, const auto* b) { return a->colHp < b->colHp; });

        for (int pass = 0; pass < 8; ++pass) {
            bool anyPush = false;
            for (auto* other : sameRow) {
                const int mL = moved->colHp;
                const int mR = moved->colHp + moved->widthHp;
                const int oL = other->colHp;
                const int oR = other->colHp + other->widthHp;
                if (mL < oR && mR > oL) {
                    const int pushRight = mR;
                    if (pushRight + other->widthHp <= hpPerRow) {
                        other->colHp = pushRight;
                    } else {
                        moved->colHp = std::clamp(oR, 0, std::max(0, hpPerRow - moved->widthHp));
                    }
                    anyPush = true;
                }
            }
            if (!anyPush) break;
        }

        // Cascade push rightward for any remaining overlaps in same row
        std::sort(sameRow.begin(), sameRow.end(), [](const auto* a, const auto* b) { return a->colHp < b->colHp; });
        for (size_t i = 0; i + 1 < sameRow.size(); ++i) {
            const int endI = sameRow[i]->colHp + sameRow[i]->widthHp;
            if (sameRow[i + 1]->colHp < endI)
                sameRow[i + 1]->colHp = std::min(std::max(0, hpPerRow - sameRow[i + 1]->widthHp), endI);
        }
    }

    uint64_t addCable(uint64_t srcMod, const std::string& srcJack, uint64_t dstMod, const std::string& dstJack, uint8_t sigType)
    {
        if (srcMod == 0 || dstMod == 0 || srcMod == dstMod || srcJack.empty() || dstJack.empty())
            return 0;
        for (const auto& c : cables) {
            if (c.srcModuleId == srcMod && c.srcJackId == srcJack && c.dstModuleId == dstMod && c.dstJackId == dstJack)
                return c.id;
        }
        RackCableModel c;
        c.id = nextCableId++;
        c.srcModuleId = srcMod;
        c.srcJackId = srcJack;
        c.dstModuleId = dstMod;
        c.dstJackId = dstJack;
        c.signalType = sigType;
        static constexpr uint32_t kSigCols[4] = {0xffd8b65au, 0xff82dca0u, 0xffff4d6du, 0xff5cb8ffu};
        c.colour = kSigCols[sigType % 4];
        cables.push_back(std::move(c));
        return cables.back().id;
    }

    bool removeCable(uint64_t cableId)
    {
        const auto prev = cables.size();
        cables.erase(std::remove_if(cables.begin(), cables.end(),
                                    [cableId](const RackCableModel& c) { return c.id == cableId; }),
                     cables.end());
        return cables.size() != prev;
    }

    bool removeModule(uint64_t modId)
    {
        const auto prev = modules.size();
        modules.erase(std::remove_if(modules.begin(), modules.end(),
                                     [modId](const RackModuleInstance& m) { return m.id == modId; }),
                      modules.end());
        if (modules.size() == prev)
            return false;
        cables.erase(std::remove_if(cables.begin(), cables.end(),
                                    [modId](const RackCableModel& c) {
                                        return c.srcModuleId == modId || c.dstModuleId == modId;
                                    }),
                     cables.end());
        return true;
    }

    [[nodiscard]] nlohmann::json toJson() const
    {
        nlohmann::json jMods = nlohmann::json::array();
        for (const auto& m : modules) {
            nlohmann::json jJacks = nlohmann::json::array();
            for (const auto& jk : m.jacks) {
                jJacks.push_back({
                    {"id", jk.id}, {"name", jk.name}, {"signalType", jk.signalType},
                    {"isOutput", jk.isOutput}, {"relX", jk.relX}, {"relY", jk.relY}
                });
            }
            jMods.push_back({
                {"id", m.id}, {"moduleTypeId", m.moduleTypeId}, {"title", m.title}, {"category", m.category},
                {"row", m.row}, {"colHp", m.colHp}, {"widthHp", m.widthHp},
                {"panelColor", m.panelColor}, {"accentColor", m.accentColor},
                {"backingNodeId", m.backingNodeId}, {"packagedModulePath", m.packagedModulePath},
                {"factorySpecId", m.factorySpecId}, {"jacks", jJacks},
                {"params", m.params}, {"missing", m.missing}
            });
        }
        nlohmann::json jCables = nlohmann::json::array();
        for (const auto& c : cables) {
            jCables.push_back({
                {"id", c.id}, {"srcModuleId", c.srcModuleId}, {"srcJackId", c.srcJackId},
                {"dstModuleId", c.dstModuleId}, {"dstJackId", c.dstJackId},
                {"signalType", c.signalType}, {"colour", c.colour}
            });
        }
        uint64_t effNextMod = nextModuleId;
        for (const auto& m : modules) effNextMod = std::max(effNextMod, m.id + 1);
        uint64_t effNextCab = nextCableId;
        for (const auto& c : cables) effNextCab = std::max(effNextCab, c.id + 1);
        return nlohmann::json{
            {"rows", rows}, {"hpPerRow", hpPerRow},
            {"rowHeightPx", rowHeightPx}, {"railGapPx", railGapPx}, {"pxPerHp", pxPerHp},
            {"panX", panX}, {"panY", panY}, {"zoom", zoom},
            {"minZoom", minZoom}, {"maxZoom", maxZoom},
            {"snapToHp", snapToHp}, {"autoPushOverlap", autoPushOverlap},
            {"cableAlpha", cableAlpha}, {"cableDroop", cableDroop}, {"cableThickness", cableThickness},
            {"showToolbar", showToolbar},
            {"allowPerformAdd", allowPerformAdd}, {"allowPerformMove", allowPerformMove}, {"allowPerformRemove", allowPerformRemove},
            {"nextModuleId", effNextMod}, {"nextCableId", effNextCab},
            {"modules", std::move(jMods)}, {"cables", std::move(jCables)}
        };
    }

    bool fromJson(const nlohmann::json& j)
    {
        if (!j.is_object()) return false;
        rows = std::clamp(j.value("rows", 2), 1, 6);
        hpPerRow = std::clamp(j.value("hpPerRow", 64), 16, 256);
        rowHeightPx = std::clamp(j.value("rowHeightPx", 148.0f), 96.0f, 260.0f);
        railGapPx = std::clamp(j.value("railGapPx", 10.0f), 0.0f, 48.0f);
        pxPerHp = std::clamp(j.value("pxPerHp", 12.0f), 6.0f, 24.0f);
        panX = j.value("panX", 0.0f);
        panY = j.value("panY", 0.0f);
        minZoom = std::clamp(j.value("minZoom", 0.35f), 0.20f, 1.0f);
        maxZoom = std::clamp(j.value("maxZoom", 2.5f), 1.0f, 4.0f);
        zoom = std::clamp(j.value("zoom", 1.0f), minZoom, maxZoom);
        snapToHp = j.value("snapToHp", true);
        autoPushOverlap = j.value("autoPushOverlap", true);
        cableAlpha = std::clamp(j.value("cableAlpha", 0.82f), 0.05f, 1.0f);
        cableDroop = std::clamp(j.value("cableDroop", 0.35f), 0.0f, 1.5f);
        cableThickness = std::clamp(j.value("cableThickness", 2.4f), 1.0f, 5.0f);
        showToolbar = j.value("showToolbar", true);
        allowPerformAdd = j.value("allowPerformAdd", true);
        allowPerformMove = j.value("allowPerformMove", true);
        allowPerformRemove = j.value("allowPerformRemove", true);
        nextModuleId = j.value("nextModuleId", uint64_t{1});
        nextCableId = j.value("nextCableId", uint64_t{1});
        modules.clear();
        if (j.contains("modules") && j["modules"].is_array()) {
            for (const auto& jm : j["modules"]) {
                RackModuleInstance m;
                m.id = jm.value("id", uint64_t{0});
                m.moduleTypeId = jm.value("moduleTypeId", "");
                m.title = jm.value("title", m.moduleTypeId);
                m.category = jm.value("category", "Module");
                m.row = jm.value("row", 0);
                m.colHp = jm.value("colHp", 0);
                m.widthHp = jm.value("widthHp", 10);
                m.panelColor = jm.value("panelColor", uint32_t{0xff16202cu});
                m.accentColor = jm.value("accentColor", uint32_t{0xff22d3eeu});
                m.backingNodeId = jm.value("backingNodeId", uint64_t{0});
                m.packagedModulePath = jm.value("packagedModulePath", "");
                m.factorySpecId = jm.value("factorySpecId", "");
                m.missing = jm.value("missing", false);
                if (jm.contains("params") && jm["params"].is_object()) {
                    for (const auto& [pk, pv] : jm["params"].items())
                        if (pv.is_number()) m.params[pk] = pv.get<float>();
                }
                if (jm.contains("jacks") && jm["jacks"].is_array()) {
                    for (const auto& jj : jm["jacks"]) {
                        RackModuleJack jk;
                        jk.id = jj.value("id", "");
                        jk.name = jj.value("name", jk.id);
                        jk.signalType = jj.value("signalType", uint8_t{0});
                        jk.isOutput = jj.value("isOutput", false);
                        jk.relX = jj.value("relX", 0.5f);
                        jk.relY = jj.value("relY", 0.84f);
                        m.jacks.push_back(std::move(jk));
                    }
                }
                nextModuleId = std::max(nextModuleId, m.id + 1);
                modules.push_back(std::move(m));
            }
        }
        cables.clear();
        if (j.contains("cables") && j["cables"].is_array()) {
            for (const auto& jc : j["cables"]) {
                RackCableModel c;
                c.id = jc.value("id", uint64_t{0});
                c.srcModuleId = jc.value("srcModuleId", uint64_t{0});
                c.srcJackId = jc.value("srcJackId", "");
                c.dstModuleId = jc.value("dstModuleId", uint64_t{0});
                c.dstJackId = jc.value("dstJackId", "");
                c.signalType = jc.value("signalType", uint8_t{0});
                c.colour = jc.value("colour", uint32_t{0xffd8b65au});
                nextCableId = std::max(nextCableId, c.id + 1);
                cables.push_back(std::move(c));
            }
        }
        return true;
    }
};

class RackCanvasUndoStack {
public:
    void push(const RackCanvasState& snap)
    {
        undo_.push_back(snap);
        if (undo_.size() > 64) undo_.erase(undo_.begin());
        redo_.clear();
    }
    [[nodiscard]] bool canUndo() const noexcept { return !undo_.empty(); }
    [[nodiscard]] bool canRedo() const noexcept { return !redo_.empty(); }
    bool undo(RackCanvasState& cur)
    {
        if (undo_.empty()) return false;
        redo_.push_back(cur);
        cur = std::move(undo_.back());
        undo_.pop_back();
        return true;
    }
    bool redo(RackCanvasState& cur)
    {
        if (redo_.empty()) return false;
        undo_.push_back(cur);
        cur = std::move(redo_.back());
        redo_.pop_back();
        return true;
    }

private:
    std::vector<RackCanvasState> undo_;
    std::vector<RackCanvasState> redo_;
};

} // namespace plugit::model
