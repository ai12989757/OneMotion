#pragma once

#include "OneMotion/core.h"

#include <functional>
#include <memory>

namespace OneMotion {

enum class Interpolation : std::uint8_t { Step, Linear };
enum class PlaybackDirection : std::uint8_t { Forward, Reverse, Alternate };

struct Keyframe {
    double timeSeconds = 0.0;
    double value = 0.0;
    Interpolation interpolation = Interpolation::Linear;
};

struct ScalarTrack {
    TargetId target;
    ChannelId channel;
    ChannelAlgorithmId algorithm = Builtin::Replace;
    int priority = 0;
    std::uint64_t order = 0;
    std::vector<Keyframe> keys;
};

struct Marker {
    double timeSeconds = 0.0;
    EventId event;
    ParameterValue payload;
};

struct Clip {
    double durationSeconds = 0.0;
    std::uint32_t iterations = 1; // zero means unbounded playback
    PlaybackDirection direction = PlaybackDirection::Forward;
    double playbackRate = 1.0;
    std::vector<ScalarTrack> tracks;
    std::vector<Marker> markers;
};

struct Sample {
    TargetId target;
    ChannelId channel;
    Value value;
    ChannelAlgorithmId algorithm = Builtin::Replace;
    int priority = 0;
    std::uint64_t order = 0;
};

using SampleBuffer = std::vector<Sample>;

struct MotionSampleContext {
    double timeSeconds = 0.0;
    double previousTimeSeconds = 0.0;
};

struct MarkerEvent {
    EventId event;
    ParameterValue payload;
};

struct MotionSampleResult {
    SampleBuffer samples;
    std::vector<MarkerEvent> markerEvents;
    bool complete = false;
};

class MotionNode {
public:
    virtual ~MotionNode() = default;
    virtual double durationSeconds() const = 0;
    virtual MotionSampleResult sample(const MotionSampleContext& context) const = 0;
};

using MotionNodePtr = std::shared_ptr<const MotionNode>;

struct MotionNodeType {
    Version version;
    bool deterministic = true;
    bool threadSafe = true;
    std::function<MotionNodePtr(std::span<const std::byte>, std::vector<Diagnostic>&)> compile;
};

using MotionNodeRegistry = Registry<MotionNodeTypeId, MotionNodeType>;

struct AnimationCompileResult {
    MotionNodePtr node;
    std::vector<Diagnostic> diagnostics;

    bool success() const;
};

AnimationCompileResult compileClip(Clip clip);

class ConstantNode final : public MotionNode {
public:
    explicit ConstantNode(SampleBuffer samples) : _samples(std::move(samples)) {}
    double durationSeconds() const override { return 0.0; }
    MotionSampleResult sample(const MotionSampleContext&) const override;

private:
    SampleBuffer _samples;
};

} // namespace OneMotion
