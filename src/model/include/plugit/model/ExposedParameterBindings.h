#pragma once
#include "plugit/model/PatchDocument.h"
#include <cstdint>
#include <string>
#include <vector>

namespace plugit::model {

// Single source of truth for the parameter bindings an exported plugin exposes
// and the order it exposes them in (Phase 7 task 7.17). The Direct Export
// validator and Factory Preset capture both call this helper, so a captured
// preset always stores the exact stable `exposedParamId`s that
// `ManifestCodegen` emits into `ExportManifest.h`.

struct ExposedParameterNote {
    std::string code;
    std::string message;
    uint64_t nodeId = 0;
};

struct ExposedParameterCollection {
    std::vector<ParameterBindingModel> parameters;
    std::vector<ExposedParameterNote> notes;
};

// Slug fallback used when a binding carries no explicit exposedParamId.
[[nodiscard]] std::string makeParamSlug(const std::string& seed);

[[nodiscard]] ExposedParameterCollection collectExposedParameterBindings(const PatchDocument& doc);

// Stable lookup key for one bound parameter (node + parameter name).
[[nodiscard]] std::string exposedParameterKey(uint64_t nodeId, const std::string& paramName);

} // namespace plugit::model
