#include "OneMotion/animation.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace OneMotion {

bool Easing::valid() const
{
    if (kind != Interpolation::CubicBezier) return kind <= Interpolation::CriticalDamping;
    return x1 >= 0 && x1 <= 1 && x2 >= 0 && x2 <= 1 && std::isfinite(y1) && std::isfinite(y2);
}

double Easing::sample(double t) const
{
    if (!std::isfinite(t) || !valid()) throw std::invalid_argument("Invalid easing curve or time");
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    const double u = 1 - t;
    switch (kind) {
    case Interpolation::Step: return 0;
    case Interpolation::Linear: return t;
    case Interpolation::EaseInQuad: return t*t;
    case Interpolation::EaseOutQuad: return 1 - u*u;
    case Interpolation::EaseInOutQuad: return t < 0.5 ? 2*t*t : 1 - 2*u*u;
    case Interpolation::EaseInCubic: return t*t*t;
    case Interpolation::EaseOutCubic: return 1 - u*u*u;
    case Interpolation::EaseInOutCubic: return t < 0.5 ? 4*t*t*t : 1 - 4*u*u*u;
    case Interpolation::EaseIn: return Easing(0.42, 0, 1, 1).sample(t);
    case Interpolation::EaseOut: return Easing(0, 0, 0.58, 1).sample(t);
    case Interpolation::EaseInOut: return Easing(0.42, 0, 0.58, 1).sample(t);
    case Interpolation::Spring:
        return (1 - std::exp(-6*t) * (std::cos(10*t) + 0.6*std::sin(10*t))) /
               (1 - std::exp(-6.0) * (std::cos(10.0) + 0.6*std::sin(10.0)));
    case Interpolation::CriticalDamping:
        return (1 - (1 + 8*t)*std::exp(-8*t)) / (1 - 9*std::exp(-8.0));
    case Interpolation::CubicBezier: break;
    }
    // Solve x(s) = time first. Bisection also handles flat tangents.
    const auto bezier = [](double s, double a, double b) {
        const double r = 1 - s;
        return s * (3*r*r*a + s*(3*r*b + s));
    };
    double low = 0, high = 1;
    for (int i = 0; i < 36; ++i) {
        const double mid = (low + high) * 0.5;
        if (bezier(mid, x1, x2) < t) low = mid;
        else high = mid;
    }
    return bezier((low + high) * 0.5, y1, y2);
}

bool Timing::valid() const
{
    return std::isfinite(durationSeconds) && durationSeconds >= 0 && easing.valid();
}

double Transition::sample(double elapsedSeconds) const
{
    if (durationSeconds <= 0 || elapsedSeconds >= durationSeconds) return to;
    return std::lerp(from, to, easing.sample(elapsedSeconds / durationSeconds));
}

namespace {

class ClipNode final : public MotionNode {
public:
    explicit ClipNode(Clip clip) : _clip(std::move(clip)) {}

    double durationSeconds() const override { return _clip.durationSeconds; }
    std::optional<double> playbackSeconds() const override
    {
        if (!_clip.iterations) return std::nullopt;
        return (_clip.durationSeconds / _clip.playbackRate) * _clip.iterations;
    }

    MotionSampleResult sample(const MotionSampleContext& context) const override
    {
        MotionSampleResult result;
        const auto [time, complete] = localTime(context.timeSeconds);
        if (!std::isfinite(context.previousTimeSeconds))
            throw std::invalid_argument("Motion sample time must be finite");
        result.complete = complete;
        result.samples.reserve(_clip.tracks.size() + _clip.valueTracks.size());
        for (const ScalarTrack& track : _clip.tracks) {
            result.samples.push_back({track.target, track.channel, scalarValue(sampleTrack(track, time)),
                                      track.algorithm, track.priority, track.order});
        }

        for (const auto& track : _clip.valueTracks) {
            result.samples.push_back({track.target, track.channel, sampleTrack(track, time),
                                      track.algorithm, track.priority, track.order});
        }
        _collect_markers(context, result);
        return result;
    }

private:
    // Traverse (previous, now] in playback order. A turn belongs to the
    // arriving leg. A wrap visits both the old end and the new start.
    void _collect_markers(const MotionSampleContext& context, MotionSampleResult& result) const
    {
        if (_clip.markers.empty() || _clip.durationSeconds == 0) return;
        const double previous = std::max(0.0, context.previousTimeSeconds);
        if (context.timeSeconds <= previous) return;
        const double period = _clip.durationSeconds / _clip.playbackRate;
        const double first = std::floor(previous / period);
        const double last = std::floor(context.timeSeconds / period);
        for (double cycle = first; cycle <= last && (!_clip.iterations || cycle < _clip.iterations); ++cycle) {
            if (cycle + 1 == cycle) {
                result.markersTruncated = true;
                return;
            }
            const bool alternate = _clip.direction == PlaybackDirection::Alternate;
            const bool backward = _clip.direction == PlaybackDirection::Reverse ||
                                  (alternate && std::fmod(cycle, 2.0) != 0);
            const auto visit = [&](const Marker& marker) {
                const double offset = backward ? _clip.durationSeconds - marker.timeSeconds : marker.timeSeconds;
                if (alternate && offset == 0) return;
                const double time = offset == _clip.durationSeconds ? (cycle + 1) * period
                    : cycle * period + offset / _clip.playbackRate;
                if (time <= previous || time > context.timeSeconds) return;
                if (result.markerEvents.size() >= context.markerLimit) {
                    result.markersTruncated = true;
                    return;
                }
                result.markerEvents.push_back({marker.event, marker.payload});
            };
            for (std::size_t i = 0; i < _clip.markers.size(); ++i) {
                visit(_clip.markers[backward ? _clip.markers.size() - 1 - i : i]);
                if (result.markersTruncated) return;
            }
        }
    }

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

    template<class Track>
    static auto sampleTrack(const Track& track, double time) -> decltype(track.keys.front().value)
    {
        if (track.keys.size() == 1 || time <= track.keys.front().timeSeconds)
            return track.keys.front().value;
        if (time >= track.keys.back().timeSeconds) return track.keys.back().value;
        const auto upper = std::upper_bound(track.keys.begin(), track.keys.end(), time,
            [](double value, const auto& key) { return value < key.timeSeconds; });
        const auto& right = *upper;
        const auto& left = *(upper - 1);
        if (right.timeSeconds <= left.timeSeconds)
            return left.value;
        const double ratio = (time - left.timeSeconds) /
                             (right.timeSeconds - left.timeSeconds);
        const double t = left.interpolation.sample(ratio);
        if constexpr (std::is_same_v<Track, ScalarTrack>)
            return std::lerp(left.value, right.value, t);
        else
            return track.interpolate(left.value, right.value, t);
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
    if (clip.tracks.empty() && clip.valueTracks.empty())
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
            if (!key.interpolation.valid())
                error("animation.invalid_easing", "invalid interpolation or Bezier controls", track.channel.value());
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

    for (const auto& track : clip.valueTracks) {
        if (!track.target || !track.channel || !track.algorithm || track.keys.empty() || !track.interpolate) {
            error("animation.invalid_track", "value track requires binding, keys and interpolator", track.channel.value());
            continue;
        }
        const auto& first = track.keys.front().value;
        double previous = -1;
        for (const auto& key : track.keys) {
            if (key.value.empty() || key.value.type() != first.type() || key.value.bytes().size() != first.bytes().size() ||
                !key.interpolation.valid() || !std::isfinite(key.timeSeconds) || key.timeSeconds < 0 ||
                key.timeSeconds <= previous || key.timeSeconds > clip.durationSeconds) {
                error("animation.invalid_value_key", "invalid value, easing or key time", track.channel.value());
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

AnimationCompileResult ClipPlayer::prepare(Clip clip, std::uint64_t now, bool continueFromCurrent) const
{
    if (_node && continueFromCurrent && clip.durationSeconds > 0) {
        const double elapsed = static_cast<double>(std::max(now, _previous) - _start) / 1000;
        const auto pose = _node->sample({elapsed, elapsed});
        const auto seed = [&](auto& track) {
            if (track.keys.empty()) return;
            auto& key = clip.direction == PlaybackDirection::Reverse ? track.keys.back() : track.keys.front();
            for (const auto& sample : pose.samples) {
                if (sample.target != track.target || sample.channel != track.channel) continue;
                if constexpr (std::is_same_v<decltype(key.value), double>) {
                    if (auto value = asScalar(sample.value)) key.value = *value;
                } else if (key.value.type() == sample.value.type()) key.value = sample.value;
            }
        };
        for (auto& track : clip.tracks) seed(track);
        for (auto& track : clip.valueTracks) seed(track);
    }
    return compileClip(std::move(clip));
}

void ClipPlayer::play(MotionNodePtr node, std::uint64_t now)
{
    if (!node) throw std::invalid_argument("Missing motion node");
    const double length = std::ceil(node->playbackSeconds().value_or(0) * 1000);
    if (std::isnan(length) || length < 0) throw std::invalid_argument("Invalid playback length");
    _node = std::move(node);
    _sampled = false;
    _start = _previous = now;
    _next = now ? now : 1;
    _end = length > 0 && length < static_cast<double>((std::numeric_limits<std::uint64_t>::max)() - now)
        ? now + static_cast<std::uint64_t>(length) : 0;
}

MotionSampleResult ClipPlayer::sample(std::uint64_t now)
{
    if (!_node) return {};
    now = std::max(now, _previous);
    const auto seconds = [&](std::uint64_t tick) { return static_cast<double>(tick - _start) / 1000; };
    auto result = _node->sample({seconds(now), seconds(_previous)});
    _previous = now;
    _sampled = true;
    const auto remaining = (_end > now ? _end : (std::numeric_limits<std::uint64_t>::max)()) - now;
    _next = result.complete ? 0 : now + std::min<std::uint64_t>(16, remaining);
    return result;
}

MotionSampleResult ConstantNode::sample(const MotionSampleContext&) const
{
    return {_samples, {}, true};
}

} // namespace OneMotion
