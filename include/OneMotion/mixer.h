#pragma once

#include "OneMotion/animation.h"

#include <functional>
#include <optional>

namespace OneMotion {

struct Contribution {
    TargetId target;
    ChannelId channel;
    Value value;
    ChannelAlgorithmId algorithm = Builtin::Replace;
    double weight = 1.0;
    int layerPriority = 0;
    std::uint64_t layerKey = 0;
    int channelPriority = 0;
    std::uint64_t order = 0;
};

struct ChannelAlgorithm {
    Version version;
    ValueTypeId valueType;
    bool deterministic = true;
    bool threadSafe = true;
    std::function<std::optional<Value>(const Value& current, const Value& incoming,
                                      double weight, std::vector<Diagnostic>&)> apply;
    // Reference for a partial contribution without a base or source channel.
    Value neutral;
};

class ChannelAlgorithmRegistry {
public:
    bool add(ChannelAlgorithmId id, ChannelAlgorithm algorithm);
    const ChannelAlgorithm* find(ChannelAlgorithmId id) const;
    bool setDefault(ValueTypeId valueType, ChannelAlgorithmId algorithm);
    ChannelAlgorithmId defaultFor(ValueTypeId valueType) const;
    void freeze();
    bool frozen() const { return _algorithms.frozen(); }

private:
    Registry<ChannelAlgorithmId, ChannelAlgorithm> _algorithms;
    std::unordered_map<ValueTypeId, ChannelAlgorithmId, IdHash> _defaults;
};

ChannelAlgorithmRegistry makeBuiltinChannelAlgorithms();

struct ChannelSelector {
    std::optional<TargetId> target;
    std::optional<ChannelId> channel;
    std::optional<ValueTypeId> valueType;

    bool matches(const Sample& sample) const;
};

struct BlendProfileRule {
    ChannelSelector selector;
    double timeScale = 1.0;
    double weightScale = 1.0;
    std::optional<ChannelAlgorithmId> algorithmOverride;
};

struct BlendProfile {
    ProfileId id;
    std::vector<BlendProfileRule> rules;
};

struct TransitionBlendContext {
    TransitionId transition;
    StateId sourceState;
    StateId targetState;
    const SampleBuffer* source = nullptr;
    const SampleBuffer* target = nullptr;
    const SampleBuffer* previousOutput = nullptr;
    double elapsedSeconds = 0.0;
    double durationSeconds = 0.0;
    double deltaSeconds = 0.0;
    double sourceWeight = 1.0;
    double targetWeight = 0.0;
    std::uint64_t generation = 0;
    const BlendProfile* profile = nullptr;
    const ParameterSnapshot* parameters = nullptr;
    Easing easing{};
    bool reversed = false;
};

struct TransitionBlendResult {
    double sourceWeight = 1.0;
    double targetWeight = 0.0;
    SampleBuffer generatedSamples;
    bool useGeneratedSamples = false;
    bool complete = false;
};

struct BlendPolicy {
    Version version;
    bool deterministic = true;
    bool threadSafe = true;
    bool needsHistory = false;
    std::function<TransitionBlendResult(const TransitionBlendContext&,
                                       std::span<const std::byte>,
                                       std::vector<Diagnostic>&)> evaluate;
};

using BlendPolicyRegistry = Registry<BlendPolicyId, BlendPolicy>;

struct InterruptContext {
    TransitionId activeTransition;
    TransitionId incomingTransition;
    StateId activeSource;
    StateId activeTarget;
    StateId incomingTarget;
    double activeRatio = 0.0;
};

struct InterruptPolicy {
    Version version;
    bool deterministic = true;
    std::function<InterruptDecision(const InterruptContext&, std::span<const std::byte>)> decide;
};

using InterruptPolicyRegistry = Registry<InterruptPolicyId, InterruptPolicy>;

struct TransitionSpec {
    TransitionSpecId id;
    BlendPolicyId blendPolicy = Builtin::CrossFadeBlend;
    InterruptPolicyId interruptPolicy = Builtin::InterruptReplace;
    double durationSeconds = 0.0;
    ProfileId profile;
    ByteBuffer blendConfig;
    ByteBuffer interruptConfig;
    Easing easing{};
};

struct MixResult {
    SampleBuffer samples;
    std::vector<Diagnostic> diagnostics;

    bool success() const;
};

class Mixer {
public:
    explicit Mixer(const ChannelAlgorithmRegistry& algorithms) : _algorithms(&algorithms) {}

    MixResult resolve(const SampleBuffer& base, std::vector<Contribution> contributions) const;

private:
    const ChannelAlgorithmRegistry* _algorithms;
};

BlendPolicyRegistry makeBuiltinBlendPolicies();
InterruptPolicyRegistry makeBuiltinInterruptPolicies();

std::vector<Contribution> makeTransitionContributions(
    const TransitionBlendContext& context, const TransitionSpec& spec,
    const BlendPolicyRegistry& policies, int layerPriority, std::uint64_t layerKey,
    std::vector<Diagnostic>& diagnostics, bool* complete = nullptr);

} // namespace OneMotion
