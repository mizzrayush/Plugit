#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "DatitEquivDspNode.h"
#include "DatitEquivSpectralNode.h"
#include "plugit/nodes/DatitVmNode.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::datit;
using namespace plugit::nodes;

namespace {

std::string loadFixture(const std::string& filename)
{
    const std::string path = std::string(PLUGIT_TEST_FIXTURES_DIR) + "/" + filename;
    std::ifstream ifs(path, std::ios::binary);
    REQUIRE(ifs.good());
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return ss.str();
}

} // namespace

TEST_CASE("Datit v2 VM vs build-time C++20 transpiled DSP node achieve <1e-6 sample parity, step snapping, and shared feed", "[phase5c][datit_v2][equivalence]")
{
    const std::string src = loadFixture("datit_v2_equiv_dsp.datit");

    DatitVmNode vmNode;
    std::string err;
    INFO("VM compile error: " << err);
    REQUIRE(vmNode.setProgramSource(src, &err));
    vmNode.prepare(48000.0, kSubBlockSize);

    plugit::generated::DatitEquivDspNode txNode;
    txNode.prepare(48000.0, kSubBlockSize);

    REQUIRE(vmNode.getLatencySamples() == 64u);
    REQUIRE(txNode.getLatencySamples() == 64u);

    // Parameter descriptor `step` parity (cutoff min=200 max=4000 step=100 -> normalized step = 100/3800)
    const auto vmParams = vmNode.getParameters();
    const auto txParams = txNode.getParameters();
    REQUIRE(vmParams.size() == txParams.size());
    REQUIRE(vmParams[0].step > 0.02f);
    REQUIRE(std::abs(vmParams[0].step - txParams[0].step) < 1.0e-5f);
    REQUIRE(std::abs(vmParams[2].step - txParams[2].step) < 1.0e-5f);

    // Apply same normalized parameters (checking discrete step snap + continuous param)
    vmNode.setParameter(0, 0.37f);
    txNode.setParameter(0, 0.37f);
    vmNode.setParameter(1, 0.62f);
    txNode.setParameter(1, 0.62f);
    vmNode.setParameter(2, 0.29f);
    txNode.setParameter(2, 0.29f);

    // Run identical feed stimulus synchronously on both VM and transpiled C++20 class
    std::vector<float> feedCh0(128), feedCh1(128);
    for (size_t i = 0; i < 128; ++i) {
        feedCh0[i] = static_cast<float>(0.4 * std::sin(2.0 * 3.14159265358979323846 * static_cast<double>(i) / 64.0));
        feedCh1[i] = static_cast<float>(0.3 * std::cos(2.0 * 3.14159265358979323846 * static_cast<double>(i) / 64.0));
    }
    REQUIRE(vmNode.triggerFeedSamples(0, feedCh0, feedCh1, 48000.0, true));
    txNode.runFeed(0, feedCh0, feedCh1);

    // Also verify two polyphonic transpiled instances share one SharedDataBank handle live
    plugit::generated::DatitEquivDspNode voice2Tx;
    voice2Tx.setSharedDataBankHandle(txNode.sharedDataBankHandle());
    voice2Tx.prepare(48000.0, kSubBlockSize);
    REQUIRE(voice2Tx.sharedDataBankHandle().get() == txNode.sharedDataBankHandle().get());
    REQUIRE(voice2Tx.sharedDataBankHandle()->find("lut")->readWrapped(16)
            == txNode.sharedDataBankHandle()->find("lut")->readWrapped(16));

    std::array<float, kSubBlockSize> inL{}, inR{}, cv1{}, cv2{};
    std::array<float, kSubBlockSize> vmOutL{}, vmOutR{}, txOutL{}, txOutR{};
    float maxAbsDiff = 0.0f;
    float peakSignal = 0.0f;
    size_t allocCount = 0;

    {
        plugit::testing::ScopedNoAllocs guard;
        for (size_t blk = 0; blk < 64; ++blk) {
            for (size_t s = 0; s < kSubBlockSize; ++s) {
                const size_t t = blk * kSubBlockSize + s;
                const double sig = 0.35 * std::sin(2.0 * 3.14159265358979323846 * 330.0 * static_cast<double>(t) / 48000.0);
                inL[s] = static_cast<float>(sig);
                inR[s] = static_cast<float>(sig * 0.75);
            }
            std::array<PortView, 4> ins{
                PortView{SignalType::Audio, inL},
                PortView{SignalType::Audio, inR},
                PortView{SignalType::CV, cv1},
                PortView{SignalType::CV, cv2},
            };
            std::array<PortView, 2> vmOuts{PortView{SignalType::Audio, vmOutL}, PortView{SignalType::Audio, vmOutR}};
            std::array<PortView, 2> txOuts{PortView{SignalType::Audio, txOutL}, PortView{SignalType::Audio, txOutR}};
            ProcessContext ctx{48000.0, kSubBlockSize};
            vmNode.processSubBlock(ctx, ins, vmOuts);
            txNode.processSubBlock(ctx, ins, txOuts);

            for (size_t s = 0; s < kSubBlockSize; ++s) {
                peakSignal = std::max(peakSignal, std::abs(vmOutL[s]));
                maxAbsDiff = std::max(maxAbsDiff, std::abs(vmOutL[s] - txOutL[s]));
                maxAbsDiff = std::max(maxAbsDiff, std::abs(vmOutR[s] - txOutR[s]));
            }
        }
        allocCount = guard.count();
    }

    INFO("maxAbsDiff = " << maxAbsDiff << ", peakSignal = " << peakSignal);
    REQUIRE(allocCount == 0);
    REQUIRE(peakSignal > 0.02f);
    REQUIRE(maxAbsDiff < 1.0e-6f);
}

TEST_CASE("Datit v2 VM vs build-time C++20 transpiled Spectral STFT node achieve <1e-6 parity and 1024 latency", "[phase5c][datit_v2][equivalence][spectral]")
{
    const std::string src = loadFixture("datit_v2_equiv_spectral.datit");

    DatitVmNode vmNode;
    REQUIRE(vmNode.setProgramSource(src));
    vmNode.prepare(48000.0, kSubBlockSize);

    plugit::generated::DatitEquivSpectralNode txNode;
    txNode.prepare(48000.0, kSubBlockSize);

    REQUIRE(vmNode.getLatencySamples() == 1024u);
    REQUIRE(txNode.getLatencySamples() == 1024u);

    vmNode.setParameter(0, 0.8f);
    txNode.setParameter(0, 0.8f);
    vmNode.setParameter(1, 0.9f);
    txNode.setParameter(1, 0.9f);

    std::array<float, kSubBlockSize> inL{}, inR{}, cv1{}, cv2{};
    std::array<float, kSubBlockSize> vmOutL{}, vmOutR{}, txOutL{}, txOutR{};
    float maxAbsDiff = 0.0f;
    float peakSignal = 0.0f;
    size_t allocCount = 0;

    {
        plugit::testing::ScopedNoAllocs guard;
        for (size_t blk = 0; blk < 128; ++blk) {
            for (size_t s = 0; s < kSubBlockSize; ++s) {
                const size_t t = blk * kSubBlockSize + s;
                const double sig = 0.4 * std::sin(2.0 * 3.14159265358979323846 * 440.0 * static_cast<double>(t) / 48000.0)
                                 + 0.2 * std::sin(2.0 * 3.14159265358979323846 * 1760.0 * static_cast<double>(t) / 48000.0);
                inL[s] = static_cast<float>(sig);
                inR[s] = static_cast<float>(sig * 0.9);
            }
            std::array<PortView, 4> ins{
                PortView{SignalType::Audio, inL},
                PortView{SignalType::Audio, inR},
                PortView{SignalType::CV, cv1},
                PortView{SignalType::CV, cv2},
            };
            std::array<PortView, 2> vmOuts{PortView{SignalType::Audio, vmOutL}, PortView{SignalType::Audio, vmOutR}};
            std::array<PortView, 2> txOuts{PortView{SignalType::Audio, txOutL}, PortView{SignalType::Audio, txOutR}};
            ProcessContext ctx{48000.0, kSubBlockSize};
            vmNode.processSubBlock(ctx, ins, vmOuts);
            txNode.processSubBlock(ctx, ins, txOuts);

            for (size_t s = 0; s < kSubBlockSize; ++s) {
                peakSignal = std::max(peakSignal, std::abs(vmOutL[s]));
                maxAbsDiff = std::max(maxAbsDiff, std::abs(vmOutL[s] - txOutL[s]));
                maxAbsDiff = std::max(maxAbsDiff, std::abs(vmOutR[s] - txOutR[s]));
            }
        }
        allocCount = guard.count();
    }

    INFO("spectral maxAbsDiff = " << maxAbsDiff << ", peakSignal = " << peakSignal);
    REQUIRE(allocCount == 0);
    REQUIRE(peakSignal > 0.05f);
    REQUIRE(maxAbsDiff < 1.0e-6f);
}
