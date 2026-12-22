# Plugit Custom Native C++ Node SDK (v1)

The Plugit C++ Node SDK allows makers to author custom pure-C++20 DSP, CV, and MIDI nodes (`CustomNodeBase`) and statically compile them directly into exported **Standalone, VST3, and CLAP** binaries.

## 1. Non-Negotiable SDK Rules
1. **ABI Version Declaration:** Every `.cpp` source must declare `PLUGIT_NODE_SDK_DECLARE_ABI(1);` right after including `"plugit_sdk/PlugitNodeSdk.h"`.
2. **Pure C++20 (Zero JUCE):** Custom DSP nodes must NOT include any `<juce_*>` header. Use only standard C++20 and `<plugit_sdk/PlugitNodeSdk.h>`.
3. **Lock-Free & Zero-Alloc Audio Thread:** Inside `processSubBlock()`, never allocate (`new`, `malloc`, `std::vector::push_back`, `std::string`), never lock (`std::mutex`), and use `CustomNodeBase::paramValue()` + `sanitize()`.
4. **Vendor-Prefixed TypeId:** Use a reverse-DNS `typeId` (e.g., `"com.acme.saturator"`). Built-in prefixes (`core.`, `gen.`, `osc.`, `flt.`, `fx.`, `mod.`, `midi.`, `cv.`, `util.`, `io.`, `poly.`, `bus.`, `ui.`, `scene.`, `host.`, `datit.`) are reserved and rejected by `ExportValidator` (`CUSTOM_NODE_RESERVED_PREFIX`).

## 2. Minimal Example (`PLUGIT_REGISTER_CUSTOM_NODE`)
```cpp
#include "plugit_sdk/PlugitNodeSdk.h"
#include <array>

PLUGIT_NODE_SDK_DECLARE_ABI(1);

class MyGainNode final : public plugit::sdk::CustomNodeBase {
public:
    MyGainNode() noexcept { initParamDefaults(); }
    const char* getTypeId() const noexcept override { return "com.acme.gain"; }
    std::span<const plugit::sdk::PortSpec> getPorts() const noexcept override {
        static constexpr std::array<plugit::sdk::PortSpec, 2> kPorts = {{
            plugit::sdk::audioIn("In"), plugit::sdk::audioOut("Out"),
        }};
        return kPorts;
    }
    std::span<const plugit::sdk::ParamSpec> getParameters() const noexcept override {
        static constexpr std::array<plugit::sdk::ParamSpec, 1> kParams = {{
            plugit::sdk::floatParam("gain", "Gain", 0.0f, 2.0f, 1.0f, 1.0f, "x"),
        }};
        return kParams;
    }
    void processSubBlock(const plugit::sdk::ProcessContext& ctx,
                         std::span<const plugit::sdk::PortView> inputs,
                         std::span<plugit::sdk::PortView> outputs) noexcept override {
        const float g = paramValue(0, 1.0f);
        for (size_t s = 0; s < ctx.numSamples; ++s) {
            const float x = (inputs.size() > 0 && s < inputs[0].audioOrCv.size()) ? sanitize(inputs[0].audioOrCv[s]) : 0.0f;
            if (outputs.size() > 0 && s < outputs[0].audioOrCv.size())
                outputs[0].audioOrCv[s] = sanitize(x * g);
        }
    }
};

PLUGIT_REGISTER_CUSTOM_NODE(MyGainNode, "com.acme.gain", "My Gain", "Custom")
```

## 3. CLI Verification & Studio Export
Validate any custom node `.cpp` file (or `.plugit` patch carrying `customCppNodes`) before compiling:
```powershell
plugit-cli check-sdk --source sdk/examples/CustomSaturatorNode.cpp --source sdk/examples/CustomFilterNode.cpp
```
Inside Studio's **Export Dialog**, click **Add .cpp...** to attach an existing `.cpp` node or **Scaffold...** to generate a ready-to-compile template.

## 4. Optional Native JUCE UI Component (`PlugitNodeUiSdk.h`)
Keep your DSP node `.cpp` pure C++20 / JUCE-free. To attach a custom native UI component to that node, create a separate `.cpp` file that includes `"plugit_sdk/PlugitNodeUiSdk.h"` and registers a factory with `PLUGIT_REGISTER_CUSTOM_NODE_UI`:
```cpp
#include "plugit_sdk/PlugitNodeUiSdk.h"

class MyNodeUi final : public juce::Component {
public:
    explicit MyNodeUi(const plugit::sdk::CustomUiContext& ctx) : ctx_(ctx) {}
private:
    plugit::sdk::CustomUiContext ctx_;
};

PLUGIT_REGISTER_CUSTOM_NODE_UI(MyNodeUi, "com.acme.gain")
```
Drop a **Custom C++ UI Slot** (`SceneWidgetKind::CustomNativeView`) in Scene Edit Mode, link its `scopeNodeId` to your custom node (or set `itemsList` to the `typeId`), and Plugit mounts and resizes it automatically with full responsive anchor support in Studio and Direct Export.

See the complete shipped reference example with live waveshaper transfer curve and rotary knobs:
- DSP node: `sdk/examples/CustomSaturatorNode.cpp`
- Native UI: `sdk/examples/CustomSaturatorUi.cpp`
