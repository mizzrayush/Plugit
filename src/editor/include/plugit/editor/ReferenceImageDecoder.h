#pragma once
#include <juce_graphics/juce_graphics.h>
#include "plugit/model/StyleProfile.h"
#include <filesystem>

namespace plugit::editor {

class ReferenceImageDecoder {
public:
    // Loads style.md and decodes first <= 4 sorted PNG/JPG/BMP/PPM files inside <folder>/references/
    // via JUCE ImageFileFormat, running K-Means + sheen + visual density analysis cleanly.
    [[nodiscard]] static model::StyleProfile loadStyleFolderWithJuceImages(
        const std::filesystem::path& styleFolder);
};

} // namespace plugit::editor
