#pragma once
#include <cstddef>
#include <cstdint>
#include <span>

namespace plugit::core {

inline constexpr size_t kMaxEventsPerSubBlock = 256;

enum class SignalType : uint8_t {
    Audio         = 0, // Sample-rate float buffer (-1.0 to 1.0)
    CV            = 1, // Sample-rate control voltage / modulation buffer
    Midi          = 2, // Timestamped MIDI event stream
    Data          = 3, // Event-driven triggers, floats, or integers
    SceneObject   = 4, // Typed 2D/3D Scene Object graph stream
    SceneMaterial = 5, // Typed PBR Scene Material stream
    SceneSurface  = 6  // Typed composable GPU Surface node stream
};

inline constexpr size_t kSignalTypeCount = 7;

[[nodiscard]] constexpr bool isDataLikeSignal(SignalType t) noexcept
{
    return t == SignalType::Data
        || t == SignalType::SceneObject
        || t == SignalType::SceneMaterial
        || t == SignalType::SceneSurface;
}

[[nodiscard]] constexpr bool areSignalTypesCompatible(SignalType src, SignalType dst) noexcept
{
    if (src == dst) return true;
    const bool srcContinuous = (src == SignalType::Audio || src == SignalType::CV);
    const bool dstContinuous = (dst == SignalType::Audio || dst == SignalType::CV);
    if (srcContinuous && dstContinuous) return true;
    if (srcContinuous && dst == SignalType::Data) return true;
    if (src == SignalType::Data && dstContinuous) return true;
    return false;
}

struct MidiEvent {
    uint8_t status = 0;
    uint8_t data1 = 0;
    uint8_t data2 = 0;
    uint32_t sampleOffset = 0;
};

struct DataAtom {
    enum class Kind : uint8_t { Bang = 0, Float = 1, Int = 2 };
    Kind kind = Kind::Bang;
    double numericValue = 0.0;
    uint32_t sampleOffset = 0;
};

// Lightweight non-owning view passed to NodeProcessor::processSubBlock().
// All backing buffers live inside CompiledExecutionTape arenas.
struct PortView {
    SignalType type = SignalType::Audio;
    std::span<float> audioOrCv{};
    std::span<MidiEvent> midiEvents{};
    size_t* midiCount = nullptr;
    std::span<DataAtom> dataEvents{};
    size_t* dataCount = nullptr;
};

struct PortDescriptor {
    const char* name = "";
    SignalType type = SignalType::Audio;
    bool isOutput = false;
};

} // namespace plugit::core
