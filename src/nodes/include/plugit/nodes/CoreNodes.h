#pragma once
#include "plugit/nodes/NodeRegistry.h"
#include <string_view>

namespace plugit::nodes {

// Phase 1 Core 35 group registrations
void registerIoNodes(NodeRegistry& registry);
void registerOscillatorNodes(NodeRegistry& registry);
void registerFilterNodes(NodeRegistry& registry);
void registerModulationNodes(NodeRegistry& registry);
void registerUtilityMathNodes(NodeRegistry& registry);
void registerEffectNodes(NodeRegistry& registry);
void registerMidiDataNodes(NodeRegistry& registry);

// Phase 1.5 Extended 45 group registrations (total 80 built-in nodes)
void registerOscillatorNodes2(NodeRegistry& registry);
void registerFilterNodes2(NodeRegistry& registry);
void registerModulationNodes2(NodeRegistry& registry);
void registerUtilityMathNodes2(NodeRegistry& registry);
void registerEffectNodes2(NodeRegistry& registry);
void registerMidiDataNodes2(NodeRegistry& registry);

// Phase 2 Polyphony, Macro & MPE group (total 95 built-in nodes)
void registerPolyNodes(NodeRegistry& registry);
void registerSubgraphIoNodes(NodeRegistry& registry);

// Phase 4B Programmable Datit VM group (total 96 built-in nodes)
void registerDatitNodes(NodeRegistry& registry);

// Phase 4D Advanced DSP, Primitive Ops, and 80 Datit Library nodes (total 228 built-in nodes)
void registerAdvancedDspNodes(NodeRegistry& registry);
void registerAdvancedDspNodes2(NodeRegistry& registry);
void registerPrimitiveOpNodes(NodeRegistry& registry);
void registerDatitLibraryNodes(NodeRegistry& registry);

// Phase 5B Graph-Programmable UI Widgets, MSE & Appearance group (total 238 built-in nodes)
void registerUiWidgetNodes(NodeRegistry& registry);

// Phase 5 Parity Hardening: Sidechain, Jack In/Out, Full Widget Suite & MIDI Learn (total 252 built-in nodes)
void registerUiWidgetNodes2(NodeRegistry& registry);

// Phase 5D Node-Based Scene Graph, 2D/3D PBR, Physics, Spatial Audio & Game Worlds
void registerSceneNodes2D(NodeRegistry& registry);
void registerSceneNodesControls(NodeRegistry& registry);
void registerSceneNodes3D(NodeRegistry& registry);
void registerSceneNodesSurface(NodeRegistry& registry);
void registerSceneNodesPhysicsSpatial(NodeRegistry& registry);
void registerSceneNodesGameWorlds(NodeRegistry& registry);

// Phase 6A Sandboxed Third-Party Hosting
void registerHostNodes(NodeRegistry& registry);

// Phase 6B Poly/Parallel Containers, Wireless Buses & 241 Extended Commercial Nodes (total 567+ built-in nodes)
void registerContainerNodes6B(NodeRegistry& registry);
void registerBusNodes6B(NodeRegistry& registry);
void registerAnalysisNodes6B(NodeRegistry& registry);
void registerDistortionDynamicsNodes6BPart1(NodeRegistry& registry);
void registerDistortionDynamicsNodes6BPart2(NodeRegistry& registry);
void registerConvolverAndReverbNodes6B(NodeRegistry& registry);
void registerSpectralAndTapeFxNodes6B(NodeRegistry& registry);
void registerSpecialtyFilterNodes6B(NodeRegistry& registry);
void registerInstrumentMacroNodes6B(NodeRegistry& registry);
void registerSamplerClipPartialsNodes6B(NodeRegistry& registry);
void registerModAndMicrotonalNodes6BPart1(NodeRegistry& registry);
void registerModAndMicrotonalNodes6BPart2(NodeRegistry& registry);
void registerMidiUtilityNodes6BPart1(NodeRegistry& registry);
void registerMidiUtilityNodes6BPart2(NodeRegistry& registry);
void registerMidiGenerativeNodes6B(NodeRegistry& registry);
void registerCompositionalNodes6B(NodeRegistry& registry);
void registerClockSequencerNodes6B(NodeRegistry& registry);
void registerRoutingMatrixNodes6B(NodeRegistry& registry);
void registerTextLogicNodes6BPart1(NodeRegistry& registry);
void registerTextLogicNodes6BPart2(NodeRegistry& registry);
void registerSystemUtilNodes6B(NodeRegistry& registry);
void registerFlagshipParityNodes6B(NodeRegistry& registry);

void registerCore35Nodes(NodeRegistry& registry);
void registerExtended45Nodes(NodeRegistry& registry);
void registerAllBuiltinNodes(NodeRegistry& registry);

// Selective registration helper for Direct Export (UsedNodesRegister.cpp).
bool registerNodeById(NodeRegistry& registry, std::string_view typeId);

} // namespace plugit::nodes
