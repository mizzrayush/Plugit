#pragma once
#include "plugit/nodes/NodeRegistry.h"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::model {

struct McpNodeDocEntry {
    std::string typeId;
    std::string displayName;
    std::string category;
    std::string summary;
    std::vector<std::string> ports;
    std::vector<std::string> parameters;
};

struct McpTutorialEntry {
    int number = 0;
    std::string id;
    std::string track;
    std::string title;
    std::string summary;
};

struct McpDatitProgramEntry {
    int number = 0;
    std::string name;
    std::string category;
    std::string paramsSpec;
    std::string algorithm;
};

struct McpDatitRunnableProgram {
    int number = 0;
    std::string id;
    std::string name;
    std::string category;
    bool isFx = true;
    bool isInstrument = false;
    std::vector<std::string> paramLabels;
    std::string source;
};

struct McpCookbookEntry {
    std::string id;
    std::string title;
    std::string category;
    std::string summary;
    std::string nodeChain;
    std::string pitfallNote;
};

struct McpDocSearchHit {
    std::string kind; // "node" | "datit" | "tutorial" | "module" | "cookbook" | "signal" | "pitfall"
    std::string id;
    std::string title;
    std::string category;
    std::string summary;
    int score = 0;
};

class McpDocsIndex {
public:
    [[nodiscard]] static std::vector<McpDocSearchHit> searchAll(
        const nodes::NodeRegistry& registry,
        std::string_view query,
        std::string_view kindFilter = "all",
        size_t maxResults = 20);

    [[nodiscard]] static McpNodeDocEntry describeNode(
        const nodes::NodeRegistry& registry,
        std::string_view typeId);

    [[nodiscard]] static const std::vector<McpTutorialEntry>& tutorialCatalog();
    [[nodiscard]] static const std::vector<McpDatitProgramEntry>& datitCatalog();
    [[nodiscard]] static const std::vector<McpDatitRunnableProgram>& datit73Programs();
    [[nodiscard]] static const McpDatitRunnableProgram* findDatit73Program(std::string_view queryOrId);
    [[nodiscard]] static const std::vector<McpCookbookEntry>& cookbookCatalog();
    [[nodiscard]] static const std::vector<std::pair<std::string, std::string>>& signalTypeDocs();
    [[nodiscard]] static const std::vector<std::pair<std::string, std::string>>& pitfallCatalog();
};

} // namespace plugit::model
