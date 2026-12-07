#include "plugit/editor/NodeCatalogSearchFilter.h"
#include <algorithm>
#include <cctype>

namespace plugit::editor {
namespace {

inline char low(char c) noexcept
{
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

int subsequenceScore(std::string_view needle, std::string_view hay) noexcept
{
    if (needle.empty()) return 10;
    size_t ni = 0;
    int consecutive = 0;
    int bonus = 0;
    for (size_t hi = 0; hi < hay.size() && ni < needle.size(); ++hi) {
        if (low(needle[ni]) == low(hay[hi])) {
            ++ni;
            ++consecutive;
            bonus += 4 + consecutive * 3;
            if (hi == 0 || hay[hi - 1] == '.' || hay[hi - 1] == '_' || hay[hi - 1] == ' ')
                bonus += 10;
        } else {
            consecutive = 0;
        }
    }
    return (ni == needle.size()) ? bonus : 0;
}

bool containsCI(std::string_view hay, std::string_view needle) noexcept
{
    if (needle.empty()) return true;
    auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
                          [](char a, char b) { return low(a) == low(b); });
    return it != hay.end();
}

} // namespace

bool NodeCatalogSearchFilter::matchesFacet(const nodes::NodeMetadata& meta, NodeCatalogFacet facet) noexcept
{
    if (facet == NodeCatalogFacet::All) return true;
    const std::string_view id = meta.typeId;
    const std::string_view cat = meta.category;

    switch (facet) {
    case NodeCatalogFacet::ContainersAndPoly:
        return id == "mod.module" || id == "mod.subgraph" || id == "mod.poly_module"
            || id == "mod.parallel_module" || id == "mod.rack_canvas" || id.rfind("poly.", 0) == 0
            || id == "core.poly_container" || id == "core.macro_group";
    case NodeCatalogFacet::WirelessBuses:
        return id.rfind("bus.", 0) == 0 || id.rfind("sub.send_", 0) == 0 || id.rfind("sub.recv_", 0) == 0;
    case NodeCatalogFacet::OscAndInstruments:
        return id.rfind("osc.", 0) == 0 || id.rfind("inst.", 0) == 0 || id.rfind("sampler.", 0) == 0;
    case NodeCatalogFacet::FiltersAndEq:
        return id.rfind("flt.", 0) == 0;
    case NodeCatalogFacet::EffectsAndReverb:
        return id.rfind("fx.", 0) == 0;
    case NodeCatalogFacet::ModAndMicrotonal:
        return id.rfind("mod.", 0) == 0 || id == "ui.scala_keyboard";
    case NodeCatalogFacet::MidiAndGenerative:
        return id.rfind("midi.", 0) == 0;
    case NodeCatalogFacet::CompositionAndSeq:
        return id.rfind("comp.", 0) == 0 || id.rfind("seq.", 0) == 0;
    case NodeCatalogFacet::RoutingAndLogic:
        return id.rfind("route.", 0) == 0 || id.rfind("logic.", 0) == 0 || id.rfind("data.", 0) == 0 || id.rfind("util.", 0) == 0;
    case NodeCatalogFacet::AnalysisAndSystem:
        return id.rfind("ana.", 0) == 0 || id.rfind("sys.", 0) == 0 || containsCI(cat, "Analysis") || containsCI(cat, "System");
    case NodeCatalogFacet::All:
    default:
        return true;
    }
}

int NodeCatalogSearchFilter::fuzzyScore(std::string_view query, const nodes::NodeMetadata& meta) noexcept
{
    if (query.empty()) return 100;

    int score = 0;
    if (containsCI(meta.typeId, query)) score += 120;
    if (containsCI(meta.displayName, query)) score += 140;
    if (containsCI(meta.category, query)) score += 60;

    if (meta.typeId.size() >= query.size() && containsCI(meta.typeId.substr(0, query.size()), query))
        score += 80;
    if (meta.displayName.size() >= query.size() && containsCI(meta.displayName.substr(0, query.size()), query))
        score += 90;

    score += subsequenceScore(query, meta.displayName);
    score += subsequenceScore(query, meta.typeId);
    return score;
}

std::vector<RankedNodeHit> NodeCatalogSearchFilter::search(
    const nodes::NodeRegistry& registry,
    std::string_view query,
    NodeCatalogFacet facet)
{
    std::vector<RankedNodeHit> hits;
    const auto all = registry.allMetadata();
    hits.reserve(all.size());

    for (const auto* meta : all) {
        if (!meta || !matchesFacet(*meta, facet))
            continue;
        const int s = fuzzyScore(query, *meta);
        if (s > 0)
            hits.push_back({meta, s});
    }

    std::sort(hits.begin(), hits.end(), [](const RankedNodeHit& a, const RankedNodeHit& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.meta->displayName < b.meta->displayName;
    });
    return hits;
}

} // namespace plugit::editor
