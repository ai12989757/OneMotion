#include "OneMotion/animation.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace OneMotion {
namespace {

class ClipNode final : public MotionNode {
public:
    explicit ClipNode(Clip clip) : _clip(std::move(clip)) {}

    double durationSeconds() const override { return _clip.durationSeconds; }

    MotionSampleResult sample(const MotionSampleContext& context) const override
    {
        MotionSampleResult result;
        const auto [time, complete] = localTime(context.timeSeconds);
        const auto [previous, ignored] = localTime(context.previousTimeSeconds);
        (void)ignored;
        result.complete = complete;
        result.samples.reserve(_clip.tracks.size());
        for (const ScalarTrack& track : _clip.tracks) {
            result.samples.push_back({track.target, track.channel, scalarValue(sampleTrack(track, time)),
                                      track.algorithm, track.priority, track.order});
        }

        if (context.timeSeconds >= context.previousTimeSeconds) {
            for (const Marker& marker : _clip.markers)
                if (marker.timeSeconds > previous && marker.timeSeconds <= time)
                    result.markerEvents.push_back({marker.event, marker.payload});
        }
        return result;
    }

private:
    std::pair<double, bool> localTime(double input) const
    {
        if (!std::isfinite(input)) throw std::invalid_argument("Motion sample time must be finite");
        if (_clip.durationSeconds <= 0.0) return {0.0, true};
        const double elapsed = std::max(0.0, input);
        const double period = _clip.durationSeconds / _clip.playbackRate;
        const double cycle = elapsed / period;
        const bool complete = _clip.iterations != 0 && cycle >= _clip.iterations;
        // Remainders preserve phase without converting unbounded cycle counts
        // to integers or overflowing elapsed*rate. A two-period remainder also
        // supplies alternate parity for long-running and very short clips.
        double local = complete ? _clip.durationSeconds
                                : (std::fmod(elapsed, period) / period) * _clip.durationSeconds;
        const bool odd = complete ? ((_clip.iterations - 1u) & 1u) != 0u :
            period <= std::numeric_limits<double>::max() / 2.0
                ? std::fmod(elapsed, period * 2.0) >= period : elapsed >= period;
        bool reverse = _clip.direction == PlaybackDirection::Reverse;
        if (_clip.direction == PlaybackDirection::Alternate && odd) reverse = true;
        if (reverse) local = _clip.durationSeconds - local;
        return {std::clamp(local, 0.0, _clip.durationSeconds), complete};
    }

    static double sampleTrack(const ScalarTrack& track, double time)
    {
        if (track.keys.size() == 1 || time <= track.keys.front().timeSeconds)
            return track.keys.front().value;
        if (time >= track.keys.back().timeSeconds) return track.keys.back().value;
        const auto upper = std::upper_bound(track.keys.begin(), track.keys.end(), time,
            [](double value, const Keyframe& key) { return value < key.timeSeconds; });
        const Keyframe& right = *upper;
        const Keyframe& left = *(upper - 1);
        if (left.interpolation == Interpolation::Step ||
            right.timeSeconds <= left.timeSeconds)
            return left.value;
        const double ratio = (time - left.timeSeconds) /
                             (right.timeSeconds - left.timeSeconds);
        return left.value + (right.value - left.value) * ratio;
    }

    Clip _clip;
};

bool hasError(const std::vector<Diagnostic>& diagnostics)
{
    return std::any_of(diagnostics.begin(), diagnostics.end(), [](const Diagnostic& value) {
        return value.severity == DiagnosticSeverity::Error;
    });
}

} // namespace

bool AnimationCompileResult::success() const
{
    return node && !hasError(diagnostics);
}

AnimationCompileResult compileClip(Clip clip)
{
    AnimationCompileResult result;
    const auto error = [&](std::string code, std::string message, std::uint64_t subject = 0) {
        result.diagnostics.push_back(
            {DiagnosticSeverity::Error, std::move(code), std::move(message), subject});
    };

    if (!std::isfinite(clip.durationSeconds) || clip.durationSeconds < 0.0)
        error("animation.invalid_duration", "clip duration must be finite and non-negative");
    if (!std::isfinite(clip.playbackRate) || clip.playbackRate <= 0.0)
        error("animation.invalid_playback_rate", "playback rate must be finite and positive");
    if (std::isfinite(clip.durationSeconds) && clip.durationSeconds>0 && std::isfinite(clip.playbackRate) && clip.playbackRate>0) {
        const double period=clip.durationSeconds/clip.playbackRate;
        if (!std::isfinite(period) || period<=0)
            error("animation.unrepresentable_period", "duration / playback rate must be a representable positive period");
    }
    if (clip.direction!=PlaybackDirection::Forward && clip.direction!=PlaybackDirection::Reverse && clip.direction!=PlaybackDirection::Alternate)
        error("animation.invalid_direction", "unknown playback direction");
    if (clip.tracks.empty())
        error("animation.no_tracks", "clip must contain at least one track");

    for (ScalarTrack& track : clip.tracks) {
        if (!track.target || !track.channel || !track.algorithm)
            error("animation.invalid_track", "track requires target, channel and algorithm",
                  track.channel.value());
        if (track.keys.empty()) {
            error("animation.no_keys", "track contains no keys", track.channel.value());
            continue;
        }
        double previous = -1.0;
        for (const Keyframe& key : track.keys) {
            if (!std::isfinite(key.timeSeconds) || !std::isfinite(key.value) ||
                key.timeSeconds < 0.0 || key.timeSeconds <= previous ||
                key.timeSeconds > clip.durationSeconds) {
                error("animation.invalid_key", "key times must be finite, increasing and in range",
                      track.channel.value());
                break;
            }
            previous = key.timeSeconds;
        }
    }

    std::stable_sort(clip.markers.begin(), clip.markers.end(),
        [](const Marker& left, const Marker& right) {
            if (left.timeSeconds != right.timeSeconds) return left.timeSeconds < right.timeSeconds;
            return left.event < right.event;
        });
    for (const Marker& marker : clip.markers)
        if (!marker.event || !std::isfinite(marker.timeSeconds) || marker.timeSeconds < 0.0 ||
            marker.timeSeconds > clip.durationSeconds)
            error("animation.invalid_marker", "marker is invalid", marker.event.value());

    if (!hasError(result.diagnostics)) result.node = std::make_shared<ClipNode>(std::move(clip));
    return result;
}

MotionSampleResult ConstantNode::sample(const MotionSampleContext&) const
{
    return {_samples, {}, true};
}

} // namespace OneMotion
