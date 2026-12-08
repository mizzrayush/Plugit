#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/LayersPaletteComponent.h"
#include "plugit/editor/SceneEditComponent.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"

using namespace plugit;

namespace {

juce::ComboBox* findWidgetStyleCombo(juce::Component& root)
{
    for (auto* c : root.getChildren()) {
        if (auto* cb = dynamic_cast<juce::ComboBox*>(c))
            if (cb->getNumItems() == 15 && cb->getItemText(0) == "(Inherit Scene Style)")
                return cb;
        if (auto* r = findWidgetStyleCombo(*c))
            return r;
    }
    return nullptr;
}

} // namespace

TEST_CASE("Widget Inspector style dropdown applies every style without deadlocking", "[boutique][inspector]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    bool loaded = proc.patchDocument().loadFactoryPreset("factory_poly_sub", proc.registry());
    if (!loaded) loaded = proc.patchDocument().loadFactoryPreset("init_poly_sub", proc.registry());
    REQUIRE(loaded);

    editor::SceneEditComponent edit(proc);
    edit.setSize(1400, 800);
    edit.setVisible(true);

    editor::LayersPaletteComponent* layers = nullptr;
    for (auto* c : edit.getChildren())
        if (auto* lp = dynamic_cast<editor::LayersPaletteComponent*>(c))
            layers = lp;
    REQUIRE(layers != nullptr);

    uint64_t wid = 0;
    {
        std::lock_guard<std::mutex> lk(proc.modelMutex());
        if (!proc.patchDocument().scene().widgets.empty())
            wid = proc.patchDocument().scene().widgets.front().id;
    }
    REQUIRE(wid != 0);
    layers->onSelectWidget(wid);

    auto* combo = findWidgetStyleCombo(edit);
    REQUIRE(combo != nullptr);

    juce::Image img(juce::Image::ARGB, 1400, 800, true);
    for (int id = 1; id <= combo->getNumItems(); ++id) {
        combo->setSelectedId(id, juce::sendNotificationSync);
        juce::Graphics g(img);
        edit.paintEntireComponent(g, false);
    }
    REQUIRE(proc.patchDocument().scene().findWidget(wid) != nullptr);
    REQUIRE(combo->getSelectedId() == combo->getNumItems());
}
