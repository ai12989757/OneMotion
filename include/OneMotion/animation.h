#pragma once

#include "OneMotion/core.h"

#include <functional>
#include <memory>

namespace OneMotion {

enum class Interpolation : std::uint8_t {
    Step, Linear, EaseIn, EaseOut, EaseInOut, EaseInQuad, EaseOutQuad, EaseInOutQuad,
    EaseInCubic, EaseOutCubic, EaseInOutCubic, CubicBezier, Spring, CriticalDamping
};

struct Easing {
    Interpolation kind = Interpolation::Linear;
    double x1 = 0, y1 = 0, x2 = 1, y2 = 1;

    constexpr Easing() = default;
    constexpr Easing(Interpolation mode) : kind(mode) {}
    constexpr Easing(double a, double b, double c, double d)
        : kind(Interpolation::CubicBezier), x1(a), y1(b), x2(c), y2(d) {}
    bool valid() const;
    double sample(double progress) const;
    constexpr bool operator==(const Easing&) const = default;
};

enum class InterruptDecision : std::uint8_t { Replace, ContinueFromCurrent, Reverse, Queue };

struct Timing {
    double durationSeconds = 0;
    Easing easing{};
    bool valid() const;
};

struct Transition {
    double from = 0, to = 1;
    double durationSeconds = 0;
    Easing easing{};
    double sample(double elapsedSeconds) const;
};
enum class PlaybackDirection : std::uint8_t { Forward, Reverse, Alternate };

struct Keyframe {
    double timeSeconds = 0.0;
    double value = 0.0;
    Easing interpolation{};
};

struct ScalarTrack {
    TargetId target;
    ChannelId channel;
    ChannelAlgorithmId algorithm = Builtin::Replace;
    int priority = 0;
    std::uint64_t order = 0;
    std::vector<Keyframe> keys;
};

struct ValueKeyframe {
    double timeSeconds = 0;
    Value value;
    Easing interpolation{};
};

// The host supplies a pure interpolation function for its own value type.
struct ValueTrack {
    TargetId target;
    ChannelId channel;
    ChannelAlgorithmId algorithm;
    int priority = 0;
    std::uint64_t order = 0;
    std::vector<ValueKeyframe> keys;
    std::function<Value(const Value&, const Value&, double)> interpolate;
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
    std::vector<ValueTrack> valueTracks;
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
    std::size_t markerLimit = 4096;
};

struct MarkerEvent {
    EventId event;
    ParameterValue payload;
};

struct MotionSampleResult {
    SampleBuffer samples;
    std::vector<MarkerEvent> markerEvents;
    bool complete = false;
    bool markersTruncated = false;
};

class MotionNode {
public:
    virtual ~MotionNode() = default;
    virtual double durationSeconds() const = 0;
    // Full wall time including repetition and playback rate. Unbounded nodes return nullopt.
    virtual std::optional<double> playbackSeconds() const { return durationSeconds(); }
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

// All timestamps use the host's monotonic millisecond clock.
class ClipPlayer {
public:
    AnimationCompileResult prepare(Clip clip, std::uint64_t now, bool continueFromCurrent = false) const;
    void play(MotionNodePtr node, std::uint64_t now);
    MotionSampleResult sample(std::uint64_t now);
    bool due(std::uint64_t now) const { return _node && (!_sampled || (_next && now >= _next)); }
    std::uint64_t nextWakeMs() const { return _next; }
    bool active() const { return bool(_node); }
    void stop() { *this = {}; }

private:
    MotionNodePtr _node;
    std::uint64_t _start = 0, _previous = 0, _next = 0, _end = 0;
    bool _sampled = false;
};

class ConstantNode final : public MotionNode {
public:
    explicit ConstantNode(SampleBuffer samples) : _samples(std::move(samples)) {}
    double durationSeconds() const override { return 0.0; }
    MotionSampleResult sample(const MotionSampleContext&) const override;

private:
    SampleBuffer _samples;
};

} // namespace OneMotion
