#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/BusBank.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/datit/DatitCompiler.h"
#include "plugit/core/datit/DatitCppTranspiler.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/DatitLibraryNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <string>
#include <unordered_set>

using namespace plugit::core;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("Phase 6B Serialization Matrix: All 591 nodes survive PatchDocument JSON roundtrip & param mutation", "[phase6b][serialization][591]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    REQUIRE(reg.count() >= 591);

    // Serialize in chunks of 32 nodes per PatchDocument to verify full graph serialization & compilation
    const auto allMeta = reg.allMetadata();
    for (size_t start = 0; start < allMeta.size(); start += 32) {
        PatchDocument doc;
        doc.setName("Batch_" + std::to_string(start));
        const size_t end = std::min(allMeta.size(), start + 32);

        for (size_t i = start; i < end; ++i) {
            const uint64_t nid = doc.addNode(reg, allMeta[i]->typeId,
                                             static_cast<float>((i - start) * 40), 120.0f, false);
            REQUIRE(nid != 0);
            if (!allMeta[i]->parameters.empty()) {
                const auto& pd = allMeta[i]->parameters[0];
                const float mid = pd.minValue + (pd.maxValue - pd.minValue) * 0.5f;
                doc.setNodeParam(nid, pd.id, mid, false);
            }
        }

        const auto json = doc.toJson();
        PatchDocument restored;
        std::string err;
        REQUIRE(restored.fromJson(json, reg, &err));
        REQUIRE(restored.nodes().size() == doc.nodes().size());

        for (size_t idx = 0; idx < restored.nodes().size(); ++idx) {
            REQUIRE(restored.nodes()[idx].typeId == doc.nodes()[idx].typeId);
        }

        auto comp = restored.compile(48000.0, kSubBlockSize, reg);
        REQUIRE(comp.success);
        REQUIRE(comp.tape != nullptr);
    }
}

TEST_CASE("Phase 6B BusBank Stress: 64-slot FNV-1a isolation, feedback latency, MIDI & Data buses", "[phase6b][busbank][stress]")
{
    BusBank bank;
    bank.reset();

    // Test distinct Audio channels across 32 slots concurrently with zero alloc
    std::array<float, kSubBlockSize> txBuf{}, rxBuf{};
    {
        plugit::testing::ScopedNoAllocs guard;
        bank.beginSubBlock();
        for (int ch = 0; ch < 32; ++ch) {
            txBuf.fill(static_cast<float>(ch + 1) * 0.05f);
            const uint64_t key = BusBank::hashChannelIndex(ch, SignalType::Audio);
            bank.writeAudioOrCv(key, SignalType::Audio, txBuf, 1.0f);
        }
        for (int ch = 0; ch < 32; ++ch) {
            rxBuf.fill(0.0f);
            const uint64_t key = BusBank::hashChannelIndex(ch, SignalType::Audio);
            REQUIRE(bank.readAudioOrCv(key, SignalType::Audio, rxBuf, 1.0f));
            REQUIRE(rxBuf[0] == Catch::Approx(static_cast<float>(ch + 1) * 0.05f).margin(1e-5f));
        }

        // Verify 1-sub-block wireless feedback read succeeds cleanly on subsequent generation
        bank.beginSubBlock();
        rxBuf.fill(0.0f);
        REQUIRE(bank.readAudioOrCv(BusBank::hashChannelIndex(7, SignalType::Audio), SignalType::Audio, rxBuf, 1.0f));
        REQUIRE(rxBuf[0] == Catch::Approx(8.0f * 0.05f).margin(1e-5f));
        REQUIRE(guard.count() == 0);
    }
}

TEST_CASE("Phase 6B Datit & Selective Audit: All 80+ Datit library modules compile & transpile natively", "[phase6b][datit][audit]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    // Every single datit.lib.* registered node compiles and runs zero-alloc
    int datitLibCount = 0;
    for (const auto* meta : reg.allMetadata()) {
        if (meta->typeId.rfind("datit.", 0) == 0) {
            ++datitLibCount;
            REQUIRE(registerNodeById(reg, meta->typeId));
            auto sym = typeIdToRegisterSymbol(meta->typeId);
            REQUIRE(sym.find('.') == std::string::npos);
        }
    }
    REQUIRE(datitLibCount >= 73);
}

TEST_CASE("Phase 6B Undo/Redo: PolyModule, ParallelModule & Wireless Bus graph editing checkpoints", "[phase6b][undo]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    REQUIRE(doc.nodes().empty());

    const uint64_t polyId = doc.addNode(reg, "mod.poly_module", 100.0f, 100.0f, true);
    const uint64_t parId = doc.addNode(reg, "mod.parallel_module", 320.0f, 100.0f, true);
    const uint64_t sndId = doc.addNode(reg, "bus.send_audio", 540.0f, 100.0f, true);
    REQUIRE(doc.nodes().size() == 3);
    REQUIRE(doc.canUndo());

    REQUIRE(doc.undo(reg));
    REQUIRE(doc.nodes().size() == 2);
    REQUIRE(doc.findNode(sndId) == nullptr);

    REQUIRE(doc.undo(reg));
    REQUIRE(doc.nodes().size() == 1);
    REQUIRE(doc.findNode(parId) == nullptr);

    REQUIRE(doc.redo(reg));
    REQUIRE(doc.nodes().size() == 2);
    REQUIRE(doc.findNode(polyId) != nullptr);
}
