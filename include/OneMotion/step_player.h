#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>

namespace OneMotion {

// An infinite sequence of equally spaced, discrete holds on the host's monotonic clock.
template<class T, std::size_t Count>
class StepPlayer {
    static_assert(Count > 0);
public:
    using Tick = std::uint64_t;

    void play(std::array<T, Count> values, Tick stepMs, Tick now)
    {
        if (!stepMs) throw std::invalid_argument("A step needs a positive duration");
        _values = std::move(values);
        _step = stepMs;
        _start = now;
        _index = 0;
        _schedule(now, stepMs);
    }

    void reset(T value)
    {
        _values[0] = std::move(value);
        _index = 0;
        _step = _next = 0;
    }

    const T& sample(Tick now)
    {
        if (_next && now >= _next) {
            const auto elapsed = now - _start;
            _index = static_cast<std::size_t>((elapsed / _step) % Count);
            _schedule(now, _step - elapsed % _step);
        }
        return value();
    }

    const T& value() const { return _values[_index]; }
    bool running() const { return _next != 0; }
    Tick nextWakeMs() const { return _next; }

private:
    void _schedule(Tick now, Tick delay)
    {
        _next = delay <= (std::numeric_limits<Tick>::max)() - now ? now + delay : 0;
    }

    std::array<T, Count> _values{};
    std::size_t _index = 0;
    Tick _start = 0, _step = 0, _next = 0;
};

} // namespace OneMotion
