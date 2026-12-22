#pragma once

#include "OneMotion/mixer.h"
#include "OneMotion/state_machine.h"

#include <deque>

namespace OneMotion {

using TransitionSpecRegistry = Registry<TransitionSpecId, TransitionSpec>;
using BlendProfileRegistry = Registry<ProfileId, BlendProfile>;

struct StateMotionBinding {
    RegionId region;
    StateId state;
    MotionNodePtr node;
    int layerPriority = 0;
    std::uint64_t layerKey = 0;
};

struct ControllerApplyResult {
    bool success = true;
    std::vector<Diagnostic> diagnostics;
    std::vector<LifecycleRecord> lifecycle;
};

struct ControllerSampleResult {
    SampleBuffer samples;
    std::vector<MarkerEvent> markers;
    std::vector<LifecycleRecord> lifecycle;
    std::vector<Diagnostic> diagnostics;

    bool success() const;
};

class MotionController {
public:
    MotionController(const BlendPolicyRegistry& blendPolicies,
                     const InterruptPolicyRegistry& interruptPolicies,
                     const ChannelAlgorithmRegistry& channelAlgorithms);

    bool addBinding(StateMotionBinding binding);
    bool addTransitionSpec(TransitionSpec spec);
    bool addBlendProfile(BlendProfile profile);
    void freezeConfiguration();

    ControllerApplyResult initialize(const StateMachineDefinition& definition,
                                     const StateMachineInstance& instance,
                                     double nowSeconds);
    ControllerApplyResult apply(const StateMachineDefinition& definition,
                                const StateMachineStepResult& step,
                                double nowSeconds);
    ControllerSampleResult sample(double nowSeconds, double deltaSeconds,
                                  const SampleBuffer& base = {});

private:
    struct ActiveTransition {
        TransitionRecord record;
        TransitionSpec spec;
        MotionNodePtr source;
        MotionNodePtr target;
        double sourceStartedAt = 0.0;
        double targetStartedAt = 0.0;
        double startedAt = 0.0;
        double previousSampleAt = 0.0;
        std::uint64_t generation = 0;
        bool reversed = false;
    };

    struct RegionPlayback {
        RegionId region;
        StateId state;
        MotionNodePtr node;
        double nodeStartedAt = 0.0;
        int layerPriority = 0;
        std::uint64_t layerKey = 0;
        std::optional<ActiveTransition> transition;
        std::deque<TransitionRecord> queuedTransitions;
    };

    const StateMotionBinding* binding(RegionId region, StateId state) const;
    ControllerApplyResult startTransition(const TransitionRecord& transition,
                                          double nowSeconds);
    SampleBuffer sampleRegion(const RegionPlayback& region, double nowSeconds,
                              double deltaSeconds, std::vector<MarkerEvent>& markers,
                              std::vector<Diagnostic>& diagnostics,
                              bool* transitionComplete = nullptr) const;

    BlendPolicyRegistry _blendPolicies;
    InterruptPolicyRegistry _interruptPolicies;
    ChannelAlgorithmRegistry _channelAlgorithms;
    std::vector<StateMotionBinding> _bindings;
    TransitionSpecRegistry _transitionSpecs;
    BlendProfileRegistry _profiles;
    std::vector<RegionPlayback> _regions;
    std::uint64_t _transitionGeneration = 0;
    bool _configurationFrozen = false;
};

} // namespace OneMotion
