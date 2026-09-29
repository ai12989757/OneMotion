# OneMotion

OneMotion is a host-independent C++20 state-machine, animation and blending runtime.

It deliberately does not know whether an event came from a mouse, keyboard, timer, AI or network, and it does not know whether an output channel targets a UI property, entity, bone, material or audio parameter. Host adapters translate inputs and commit the resulting values.

## Targets

- `OneMotion::Core` — stable IDs, parameters, values, diagnostics and registry primitives.
- `OneMotion::StateMachine` — deterministic event/parameter-driven state decisions.
- `OneMotion::Animation` — clips, scalar tracks, markers and extensible motion nodes.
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
- Scalar clip sampling, looping, direction and markers
- Registered transition blend policies and channel algorithms
- Crossfade, step, replace, add, multiply and weighted-mix built-ins
- Blend profiles, layers and registered interrupt policies
- State-to-motion controller with replace, continue-current, reverse and queue behavior
- Optional OneAnimData scalar-curve adapter

See [the architecture and development document](Docs/OneMotion架构与开发文档.md) for boundaries, UE comparison, roadmap and migration guidance.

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
