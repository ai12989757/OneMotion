# OneMotion

OneMotion is a host-independent C++20 state-machine, animation and blending runtime.

It deliberately does not know whether an event came from a mouse, keyboard, timer, AI or network, and it does not know whether an output channel targets a UI property, entity, bone, material or audio parameter. Host adapters translate inputs and commit the resulting values.

## Targets

- `OneMotion::Core` — stable IDs, parameters, values, diagnostics and registry primitives.
- `OneMotion::StateMachine` — deterministic event/parameter-driven state decisions.
- `OneMotion::Animation` — clips, scalar tracks, markers and extensible motion nodes.
  `StepPlayer<T, Count>` repeats equally spaced values on a monotonic millisecond clock. Call `play(values, stepMs, now)` to start or replace a sequence and `sample(now)` to read it. The next wake is the absolute time of the next step, even after skipped frames. `reset(value)` cancels playback. A zero wake means the player is idle or the next boundary exceeds the clock range.
- `OneMotion::Mixer` — transition policies, channel algorithms, profiles and layered contributions.
- `OneMotion::Controller` — connects state transitions to motion playback.
- `OneMotion::AnimDataAdapter` — optional adapter for [OneAnimData](https://github.com/ai12989757/OneAnimData).

The state-machine target does not depend on animation, mixing, UI or engine code.

## Current first-version capabilities

- Entry states and orthogonal regions
- Events and immutable parameter snapshots
- Serializable condition tree plus registered custom condition opcodes
- State, alias and AnyState transition sources
- Stable transition priority and transactional rollback on transition-limit failure
- Opaque state payloads and actions
- Lifecycle records, snapshots and restore
- Scalar and typed value tracks, per-key easing, looping, direction, and markers
- Clock-driven clip playback and interruptible pose-to-pose tweens
- Registered transition blend policies and channel algorithms
- Crossfade, step, replace, add, multiply and weighted-mix built-ins
- Blend profiles, layers and registered interrupt policies
- State-to-motion controller with replace, continue-current, reverse and queue behavior
- Optional OneAnimData scalar-curve adapter

See [the architecture and development document](Docs/OneMotion架构与开发文档.md) for boundaries, UE comparison, roadmap and migration guidance.

## Pose transitions

Link `OneMotion::Animation` and include `OneMotion/tween.h`. Supply monotonic
millisecond timestamps from the host. Timing durations are in seconds.

```cpp
struct Pose {
    float x, opacity;
    bool operator==(const Pose&) const = default;
};
using Blend = OneMotion::Fields<&Pose::x, &Pose::opacity>;
OneMotion::Tween<Pose, OneMotion::Bounded<Blend>> player({0, 0});
player.transitionTo({80, 1}, {0.2, OneMotion::Interpolation::EaseOutCubic}, 1000);
auto midway = player.sample(1100);
player.transitionTo({0, 0}, {0.2}, 1100, OneMotion::InterruptDecision::Reverse);
auto restored = player.sample(1200);
```

- `play(from, to, timing, now)` replaces playback. Its optional final timeout holds the first pose until `resume(now)` or timeout, useful for asynchronous presentation.
- The optional final `Tween<T>::Path` argument on `play` and `transitionTo` accepts interior poses at strictly increasing fractions between zero and one. The timing curve applies to each interval. Set `path.reversed = true` to traverse the same poses and curves backwards, supplying the endpoints in playback order. A mid-flight reversal preserves the entire path.
- `transitionTo` samples an active tween at the event time. Reverse retraces a matching segment, falling back to continuation for a different destination. Queue preserves order and carries elapsed time across segment boundaries.
- `nextWakeMs()` returns an absolute deadline, or zero when idle. `cancel()` freezes the sampled pose, `finish()` jumps to the final target, and `restore()` restores the start of the current request.
- Scalars and fixed arrays interpolate directly. Use `Fields` for numeric members or supply a callable for domain-specific interpolation. `Bounded` clamps eased progress for channels that cannot overshoot.
- `ClipPlayer::prepare` can seed a replacement clip at interruption time. A failed preparation leaves the old player intact. Pass the compiled node to `play`, then call `sample` when due.
- `ValueTrack` accepts a typed POD interpolator via `valueInterpolator<T>`. The host owns the type ID and representation. Register a matching channel algorithm for mixing.

Markers use the interval `(previous, now]` in playback order. Wraps visit the end and next start, while alternate turns fire once. Sampling defaults to 4096 marker events per call. Adjust `MotionSampleContext::markerLimit` and check `markersTruncated` for large seeks.

For built-in blends, `timeScale` multiplies elapsed time per channel. Zero holds until the nominal end. A transition completes when all participating channels finish. Partial contributions without a base use the algorithm's neutral value. Scalar replacement and addition use zero, multiplication uses one. Supply a base or a neutral for custom channels. Zero-weight contributions have no effect.

## Build

OneMotion supports CMake 3.24+ for standalone builds and host integration. Targets
listed above are real linkable libraries with transitive dependencies:

```cmake
add_subdirectory(Lib/OneMotion)
target_link_libraries(my_host PRIVATE OneMotion::Controller)
```

Standalone build and tests:

```bat
cmake -S . -B build/cmake
cmake --build build/cmake --config Debug
ctest --test-dir build/cmake -C Debug --output-on-failure
```

Tests default to enabled for standalone builds and disabled when embedded.
Set `ONEMOTION_ANIMDATA_DIR` to enable the optional adapter. The original direct
Visual Studio script remains available; it discovers the x64 toolchain and runs tests:

```bat
build.bat Debug
build.bat Release
build.bat Asan
```

Build products are written to `build\<Configuration>`. To also compile and test the
optional OneAnimData adapter, pass the directory containing `one_anim_data.h`:

```bat
build.bat Debug D:\path\to\OneAnimData
```

## Minimal state-machine flow

1. Build a `StateMachineDocument` from code or a host-owned file format.
2. Compile it against a frozen `ConditionRegistry`.
3. Create a `StateMachineInstance`.
4. Submit an event batch and one `ParameterSnapshot`.
5. Consume transition records and opaque actions, or pass them to `MotionController`.

All runtime string lookup, document migration and host object resolution should happen outside the per-frame hot path.

Clip iterations=0 plays indefinitely. Forward, reverse and alternate direction use a floating-point remainder in real time; phase evaluation does not convert unbounded cycle counts to integers. Compilation rejects a duration/rate pair whose positive period cannot be represented. Sampling requires finite timestamps. Finite alternate playback finishes at the endpoint of its final iteration.
