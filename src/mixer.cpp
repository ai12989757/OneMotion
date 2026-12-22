#include "OneMotion/mixer.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace OneMotion {
namespace {

struct ChannelKey {
    TargetId target;
    ChannelId channel;

    friend bool operator<(const ChannelKey& left, const ChannelKey& right)
    {
        return std::tie(left.target, left.channel) < std::tie(right.target, right.channel);
    }
};

bool hasError(const std::vector<Diagnostic>& diagnostics)
{
    return std::any_of(diagnostics.begin(), diagnostics.end(), [](const Diagnostic& value) {
        return value.severity == DiagnosticSeverity::Error;
    });
}

std::optional<Value> scalarApply(const Value& current, const Value& incoming, double weight,
                                 ChannelAlgorithmId mode, std::vector<Diagnostic>& diagnostics)
{
    const auto base = asScalar(current);
    const auto value = asScalar(incoming);
    if (!base || !value) {
        diagnostics.push_back({DiagnosticSeverity::Error, "mixer.scalar_type",
            "built-in scalar algorithm received a non-scalar value", mode.value()});
        return std::nullopt;
    }
    const double clamped = std::clamp(weight, 0.0, 1.0);
    if (mode == Builtin::Add) return scalarValue(*base + *value * weight);
    if (mode == Builtin::Multiply)
        return scalarValue(*base * (1.0 + (*value - 1.0) * clamped));
    return scalarValue(*base + (*value - *base) * clamped);
}

BlendProfileRule matchingRule(const BlendProfile* profile, const Sample& sample)
{
    if (profile)
        for (const BlendProfileRule& rule : profile->rules)
            if (rule.selector.matches(sample)) return rule;
    return {};
}

} // namespace

bool ChannelAlgorithmRegistry::add(ChannelAlgorithmId id, ChannelAlgorithm algorithm)
{
    return _algorithms.add(id, std::move(algorithm));
}

const ChannelAlgorithm* ChannelAlgorithmRegistry::find(ChannelAlgorithmId id) const
{
    return _algorithms.find(id);
}

bool ChannelAlgorithmRegistry::setDefault(ValueTypeId valueType,
                                          ChannelAlgorithmId algorithm)
{
    if (_algorithms.frozen() || !valueType || !_algorithms.contains(algorithm)) return false;
    _defaults[valueType] = algorithm;
    return true;
}

ChannelAlgorithmId ChannelAlgorithmRegistry::defaultFor(ValueTypeId valueType) const
{
    const auto found = _defaults.find(valueType);
    return found == _defaults.end() ? ChannelAlgorithmId{} : found->second;
}

void ChannelAlgorithmRegistry::freeze()
{
    _algorithms.freeze();
}

ChannelAlgorithmRegistry makeBuiltinChannelAlgorithms()
{
    ChannelAlgorithmRegistry result;
    for (const ChannelAlgorithmId id :
         {Builtin::Replace, Builtin::Add, Builtin::Multiply, Builtin::WeightedMix}) {
        ChannelAlgorithm algorithm;
        algorithm.valueType = Builtin::ScalarValue;
        algorithm.neutral = scalarValue(id == Builtin::Multiply ? 1.0 : 0.0);
        algorithm.apply = [id](const Value& current, const Value& incoming, double weight,
                               std::vector<Diagnostic>& diagnostics) {
            return scalarApply(current, incoming, weight, id, diagnostics);
        };
        result.add(id, std::move(algorithm));
    }
    result.setDefault(Builtin::ScalarValue, Builtin::Replace);
    return result;
}

bool ChannelSelector::matches(const Sample& sample) const
{
    return (!target || *target == sample.target) && (!channel || *channel == sample.channel) &&
           (!valueType || *valueType == sample.value.type());
}

bool MixResult::success() const
{
    return !hasError(diagnostics);
}

MixResult Mixer::resolve(const SampleBuffer& base,
                         std::vector<Contribution> contributions) const
{
    MixResult result;
    if (!_algorithms) {
        result.diagnostics.push_back({DiagnosticSeverity::Error, "mixer.no_registry",
                                      "channel algorithm registry is missing", 0});
        return result;
    }

    std::map<ChannelKey, Value> values;
    std::map<ChannelKey, Sample> metadata;
    for (const Sample& sample : base) {
        const ChannelKey key{sample.target, sample.channel};
        values[key] = sample.value;
        metadata[key] = sample;
    }

    std::stable_sort(contributions.begin(), contributions.end(),
        [](const Contribution& left, const Contribution& right) {
            return std::tie(left.layerPriority, left.layerKey, left.channelPriority, left.order,
                            left.target, left.channel) <
                   std::tie(right.layerPriority, right.layerKey, right.channelPriority, right.order,
                            right.target, right.channel);
        });

    for (const Contribution& contribution : contributions) {
        if (!contribution.target || !contribution.channel || contribution.value.empty() ||
            !std::isfinite(contribution.weight)) {
            result.diagnostics.push_back({DiagnosticSeverity::Error, "mixer.invalid_contribution",
                                          "contribution is invalid", contribution.channel.value()});
            continue;
        }
        if (contribution.weight == 0) continue;
        const ChannelKey key{contribution.target, contribution.channel};
        ChannelAlgorithmId algorithmId = contribution.algorithm;
        if (!algorithmId) algorithmId = _algorithms->defaultFor(contribution.value.type());
        const ChannelAlgorithm* algorithm = _algorithms->find(algorithmId);
        if (!algorithm || !algorithm->apply) {
            result.diagnostics.push_back({DiagnosticSeverity::Error,
                "mixer.unknown_algorithm", "channel algorithm is not registered",
                algorithmId.value()});
            continue;
        }
        if (algorithm->valueType && algorithm->valueType != contribution.value.type()) {
            result.diagnostics.push_back({DiagnosticSeverity::Error,
                "mixer.algorithm_type", "channel algorithm does not support the value type",
                algorithmId.value()});
            continue;
        }
        auto found = values.find(key);
        if (found == values.end()) {
            metadata[key] = {contribution.target, contribution.channel, contribution.value,
                             algorithmId, contribution.channelPriority, contribution.order};
            if (contribution.weight == 1.0) {
                values.emplace(key, contribution.value);
                continue;
            }
            if (algorithm->neutral.empty()) {
                result.diagnostics.push_back({DiagnosticSeverity::Error, "mixer.missing_reference",
                    "partial contribution requires a base or algorithm neutral", contribution.channel.value()});
                continue;
            }
            found = values.emplace(key, algorithm->neutral).first;
        }
        const auto mixed = algorithm->apply(found->second, contribution.value,
                                            contribution.weight, result.diagnostics);
        if (mixed) found->second = *mixed;
        metadata[key].algorithm = algorithmId;
    }

    if (hasError(result.diagnostics)) return result;
    result.samples.reserve(values.size());
    for (auto& [key, value] : values) {
        Sample sample = metadata[key];
        sample.value = std::move(value);
        result.samples.push_back(std::move(sample));
    }
    return result;
}

BlendPolicyRegistry makeBuiltinBlendPolicies()
{
    BlendPolicyRegistry result;
    BlendPolicy step;
    step.evaluate = [](const TransitionBlendContext& context, std::span<const std::byte>,
                       std::vector<Diagnostic>&) {
        const bool complete = context.durationSeconds <= 0.0 ||
                              context.elapsedSeconds >= context.durationSeconds;
        return TransitionBlendResult{complete ? 0.0 : 1.0, complete ? 1.0 : 0.0, {}, false,
                                     complete};
    };
    result.add(Builtin::StepBlend, std::move(step));

    BlendPolicy crossFade;
    crossFade.evaluate = [](const TransitionBlendContext& context, std::span<const std::byte>,
                            std::vector<Diagnostic>& diagnostics) {
        if (!std::isfinite(context.durationSeconds) || context.durationSeconds < 0.0) {
            diagnostics.push_back({DiagnosticSeverity::Error, "blend.invalid_duration",
                                    "transition duration is invalid", context.transition.value()});
            return TransitionBlendResult{};
        }
        const double ratio = context.durationSeconds <= 0.0
            ? 1.0
            : std::clamp(context.elapsedSeconds / context.durationSeconds, 0.0, 1.0);
        const double eased = context.reversed ? 1 - context.easing.sample(1 - ratio)
                                              : context.easing.sample(ratio);
        const double weight = std::clamp(eased, 0.0, 1.0);
        return TransitionBlendResult{1.0 - weight, weight, {}, false, ratio >= 1.0};
    };
    result.add(Builtin::CrossFadeBlend, std::move(crossFade));
    return result;
}

InterruptPolicyRegistry makeBuiltinInterruptPolicies()
{
    InterruptPolicyRegistry result;
    const auto add = [&](InterruptPolicyId id, InterruptDecision decision) {
        InterruptPolicy policy;
        policy.decide = [decision](const InterruptContext&, std::span<const std::byte>) {
            return decision;
        };
        result.add(id, std::move(policy));
    };
    add(Builtin::InterruptReplace, InterruptDecision::Replace);
    add(Builtin::InterruptContinue, InterruptDecision::ContinueFromCurrent);
    add(Builtin::InterruptReverse, InterruptDecision::Reverse);
    add(Builtin::InterruptQueue, InterruptDecision::Queue);
    return result;
}

std::vector<Contribution> makeTransitionContributions(
    const TransitionBlendContext& context, const TransitionSpec& spec,
    const BlendPolicyRegistry& policies, int layerPriority, std::uint64_t layerKey,
    std::vector<Diagnostic>& diagnostics, bool* complete)
{
    std::vector<Contribution> result;
    const BlendPolicy* policy = policies.find(spec.blendPolicy);
    if (!policy || !policy->evaluate) {
        diagnostics.push_back({DiagnosticSeverity::Error, "blend.unknown_policy",
                               "transition blend policy is not registered",
                               spec.blendPolicy.value()});
        return result;
    }
    TransitionBlendContext adjusted = context;
    if (!Timing{spec.durationSeconds, spec.easing}.valid() || !std::isfinite(context.elapsedSeconds)) {
        diagnostics.push_back({DiagnosticSeverity::Error, "blend.invalid_timing",
            "invalid transition timing", context.transition.value()});
        return {};
    }
    adjusted.durationSeconds = spec.durationSeconds;
    adjusted.easing = spec.easing;
    const TransitionBlendResult evaluated =
        policy->evaluate(adjusted, spec.blendConfig, diagnostics);
    if (hasError(diagnostics)) return result;
    if (complete) *complete = evaluated.complete;

    if (evaluated.useGeneratedSamples) {
        for (const Sample& sample : evaluated.generatedSamples)
            result.push_back({sample.target, sample.channel, sample.value, sample.algorithm, 1.0,
                              layerPriority, layerKey, sample.priority, sample.order});
        return result;
    }

    // Seed paired replacement channels with the full source. Applying both
    // weights against a neutral would attenuate the source twice.
    const bool timed = spec.blendPolicy == Builtin::CrossFadeBlend || spec.blendPolicy == Builtin::StepBlend;
    bool allComplete = true;
    bool any = false;
    const auto append = [&](const SampleBuffer* samples, bool target) {
        if (!samples) return;
        for (const Sample& sample : *samples) {
            const BlendProfileRule rule = matchingRule(context.profile, sample);
            if (!std::isfinite(rule.timeScale) || rule.timeScale < 0 ||
                !std::isfinite(rule.weightScale) || rule.weightScale < 0) {
                diagnostics.push_back({DiagnosticSeverity::Error, "blend.invalid_profile",
                    "invalid channel time or weight scale", sample.channel.value()});
                return;
            }
            auto weights = evaluated;
            if (timed && rule.timeScale != 1) {
                auto channel = adjusted;
                if (rule.timeScale == 0) {
                    channel.elapsedSeconds = context.elapsedSeconds < spec.durationSeconds ? 0 : spec.durationSeconds;
                } else {
                    channel.elapsedSeconds = context.elapsedSeconds * rule.timeScale;
                }
                weights = policy->evaluate(channel, spec.blendConfig, diagnostics);
            }
            any = true;
            allComplete = allComplete && weights.complete;
            const auto algorithm = rule.algorithmOverride.value_or(sample.algorithm);
            double weight = target ? weights.targetWeight : weights.sourceWeight;
            if (!target && weight > 0 && context.target && algorithm != Builtin::Add &&
                algorithm != Builtin::Multiply && std::any_of(context.target->begin(), context.target->end(),
                    [&](const Sample& other) { return sample.target == other.target && sample.channel == other.channel; }))
                weight = 1;
            result.push_back({sample.target, sample.channel, sample.value, algorithm, weight * rule.weightScale,
                              layerPriority, layerKey, sample.priority, sample.order + (target ? 1ull << 63u : 0)});
        }
    };
    append(context.source, false);
    append(context.target, true);
    if (complete && any) *complete = allComplete;
    return result;
}

} // namespace OneMotion
