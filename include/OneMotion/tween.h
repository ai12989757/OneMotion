#pragma once

#include "OneMotion/animation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>

namespace OneMotion {

struct LinearInterpolation {
    template<class T>
    T operator()(T from, T to, double t) const
    {
        const auto value = std::lerp(from, to, t);
        if constexpr (std::is_integral_v<T>) {
            if (value >= static_cast<double>((std::numeric_limits<T>::max)())) return (std::numeric_limits<T>::max)();
            if (value <= static_cast<double>((std::numeric_limits<T>::lowest)())) return (std::numeric_limits<T>::lowest)();
            return static_cast<T>(std::round(value));
        }
        return static_cast<T>(value);
    }

    template<class T, std::size_t N>
    std::array<T, N> operator()(std::array<T, N> from, const std::array<T, N>& to, double t) const
    {
        for (std::size_t i = 0; i < N; ++i) from[i] = (*this)(from[i], to[i], t);
        return from;
    }
};

template<class Interpolate>
struct Bounded {
    template<class T>
    T operator()(const T& from, const T& to, double t) const
    {
        return Interpolate{}(from, to, std::clamp(t, 0.0, 1.0));
    }
};

template<auto... Members>
struct Fields {
    template<class T>
    T operator()(T from, const T& to, double t) const
    {
        ((from.*Members = LinearInterpolation{}(from.*Members, to.*Members, t)), ...);
        return from;
    }
};

template<class T, class Interpolate = LinearInterpolation>
auto valueInterpolator(ValueTypeId type, Interpolate interpolate = {})
{
    return [type, interpolate](const Value& from, const Value& to, double t) {
        const auto a = from.readPod<T>(type);
        const auto b = to.readPod<T>(type);
        if (!a || !b) throw std::invalid_argument("Value track type mismatch");
        return Value::fromPod(type, interpolate(*a, *b, t));
    };
}

// Host timestamps are monotonic milliseconds. The queue allocates only when used.
template<class T, class Interpolate = LinearInterpolation>
class Tween {
public:
    using Tick = std::uint64_t;

    // Interior poses use normalized time. Reversed paths still take the
    // actual start and destination in playback order, including on retarget.
    struct Waypoint {
        double at;
        T value;
        // Curve from this pose to the next, in forward path order.
        std::optional<Easing> outgoing{};
    };
    struct Path {
        std::vector<Waypoint> via;
        bool reversed = false;
        // Optional logical destination for asymmetric transitions. Unlike
        // reversed, this only selects whether an interruption retraces.
        std::optional<bool> towardEnd{};
    };

    explicit Tween(T initial = {}, Interpolate interpolate = {})
        : _interpolate(std::move(interpolate)), _from(initial), _to(initial), _current(initial), _baseline(initial) {}

    const T& value() const { return _current; }
    const T& target() const { return _backward ? _from : _to; }
    bool running() const { return _next != 0; }
    Tick nextWakeMs() const { return _next; }

    void reset(T value)
    {
        cancel();
        _baseline = _from = _to = _current = std::move(value);
    }

    void cancel()
    {
        _next = _readyBy = 0;
        _backward = false;
        _queue.clear();
        _path = {};
        _from = _to = _current;
    }

    void restore() { reset(_baseline); }

    void finish()
    {
        _current = _queue.empty() ? target() : _queue.back().to;
        cancel();
    }

    void transitionTo(T to, Timing timing, Tick now,
                      InterruptDecision policy = InterruptDecision::ContinueFromCurrent, Path path = {})
    {
        play(_current, std::move(to), timing, now, policy, 0, std::move(path));
    }

    // Replace uses the supplied start pose. Continue samples at request time,
    // even between frames. Reverse retraces the active curve when possible.
    void play(T from, T to, Timing timing, Tick now,
              InterruptDecision policy = InterruptDecision::Replace, Tick readyTimeout = 0, Path path = {})
    {
        if (!timing.valid() || timing.durationSeconds * 1000 >= static_cast<double>(MAX_TICK - now))
            throw std::invalid_argument("Invalid tween timing");
        double previous = 0;
        for (const auto& key : path.via) {
            if (!(key.at > previous && key.at < 1))
                throw std::invalid_argument("Tween waypoints must be strictly increasing inside (0, 1)");
            if (key.outgoing && !key.outgoing->valid())
                throw std::invalid_argument("Invalid tween waypoint easing");
            previous = key.at;
        }
        if (running() && policy != InterruptDecision::Replace) {
            sample(now);
            if (policy == InterruptDecision::Queue && running()) {
                _queue.push_back({std::move(to), timing, std::move(path)});
                return;
            }
            if (running() && policy == InterruptDecision::Reverse && timing.durationSeconds > 0) {
                bool retrace = false;
                if (path.towardEnd && _path.towardEnd) {
                    const bool destination = _backward ? !*_path.towardEnd : *_path.towardEnd;
                    retrace = *path.towardEnd != destination;
                } else if constexpr (requires { to == _from; })
                    retrace = to == (_backward ? _to : _from);
                if (retrace) {
                    reverse(now);
                    return;
                }
            }
            from = _current;
        }
        _queue.clear();
        _baseline = from;
        _begin(std::move(from), std::move(to), timing, now, std::move(path));
        if (running() && readyTimeout) _readyBy = _next = _add(now, readyTimeout);
    }

    // Hold the first pose until the host has a presentable frame.
    void resume(Tick now)
    {
        if (!_readyBy) return;
        _readyBy = 0;
        _start = now;
        _next = _add(now, 1);
    }

    void reverse(Tick now)
    {
        if (!running()) return;
        sample(now);
        _queue.clear();
        _readyBy = 0;
        _backward = !_backward;
        _start = now;
        _next = _add(now, 1);
        if (_position == (_backward ? 0 : _duration)) finish();
    }

    const T& sample(Tick now)
    {
        if (_readyBy && now >= _readyBy) resume(_readyBy);
        if (_readyBy || !running() || now < _start) return _current;
        while (running()) {
            const Tick remaining = _backward ? _position : _duration - _position;
            const Tick elapsed = now - _start;
            if (elapsed < remaining) {
                _position = _backward ? _position - elapsed : _position + elapsed;
                _start = now;
                Tick delay = std::min<Tick>(16, remaining - elapsed);
                _current = _sample_path(delay);
                _next = _add(now, delay);
                break;
            }
            _current = target();
            _position = _backward ? 0 : _duration;
            _next = 0;
            if (_queue.empty()) break;
            auto queued = std::move(_queue.front());
            _queue.erase(_queue.begin());
            _begin(_current, std::move(queued.to), queued.timing, _start + remaining, std::move(queued.path));
        }
        return _current;
    }

private:
    struct Request { T to; Timing timing; Path path; };

    T _sample_path(Tick& delay)
    {
        const auto& keys = _path.via;
        const double duration = static_cast<double>(_duration);
        const double position = static_cast<double>(_path.reversed ? _duration - _position : _position);
        const double t = position / duration;
        if (keys.empty() && !_path.reversed) return _interpolate(_from, _to, _curve.sample(t));
        const auto next = std::lower_bound(keys.begin(), keys.end(), t,
            [](const Waypoint& key, double time) { return key.at < time; });
        // Short poses must be observable even between two regular frames.
        if (!keys.empty()) {
            const bool decreasing = _path.reversed != _backward;
            auto boundary = next;
            if (!decreasing && boundary != keys.end() && boundary->at == t) ++boundary;
            if (decreasing && boundary != keys.end() && boundary->at == t) {
                delay = 1;
            } else if (decreasing ? boundary != keys.begin() : boundary != keys.end()) {
                const double key = decreasing ? (boundary - 1)->at : boundary->at;
                // Compare absolute ticks so an integral step never rounds up by one after subtraction.
                const double frame = key * duration;
                const double nearest = std::round(frame);
                const double ticks = std::abs((nearest / duration == key ? nearest : frame) - position);
                if (ticks < delay) delay = std::max<Tick>(1, static_cast<Tick>(std::ceil(ticks)));
            }
        }
        const auto& first = _path.reversed ? _to : _from;
        const auto& last = _path.reversed ? _from : _to;
        const auto& a = next == keys.begin() ? first : (next - 1)->value;
        const auto& b = next == keys.end() ? last : next->value;
        const double left = next == keys.begin() ? 0 : (next - 1)->at;
        const double right = next == keys.end() ? 1 : next->at;
        const auto& easing = next != keys.begin() && (next - 1)->outgoing ? *(next - 1)->outgoing : _curve;
        return _interpolate(a, b, easing.sample((t - left) / (right - left)));
    }
    static constexpr Tick MAX_TICK = (std::numeric_limits<Tick>::max)();
    static Tick _add(Tick now, Tick step) { return now + std::min(step, MAX_TICK - now); }

    void _begin(T from, T to, Timing timing, Tick now, Path path)
    {
        _path = std::move(path);
        _from = _current = std::move(from);
        _to = std::move(to);
        _curve = timing.easing;
        _duration = static_cast<Tick>(std::ceil(timing.durationSeconds * 1000));
        _start = now;
        _position = _readyBy = 0;
        _backward = false;
        _next = _add(now, 1);
        if (!_duration && _queue.empty()) finish();
    }

    Path _path;
    Interpolate _interpolate;
    T _from, _to, _current, _baseline;
    Easing _curve{};
    Tick _start = 0, _position = 0, _duration = 0, _next = 0, _readyBy = 0;
    bool _backward = false;
    std::vector<Request> _queue;
};

} // namespace OneMotion
