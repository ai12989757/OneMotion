#include "OneMotion/controller.h"

#include <algorithm>
#include <cmath>

namespace OneMotion {
namespace {

bool hasError(const std::vector<Diagnostic>& diagnostics)
{
    return std::any_of(diagnostics.begin(), diagnostics.end(), [](const Diagnostic& value) {
        return value.severity == DiagnosticSeverity::Error;
    });
}

void appendSamplesAsContributions(const SampleBuffer& samples, double weight,
                                  int layerPriority, std::uint64_t layerKey,
                                  std::vector<Contribution>& output)
{
    for (const Sample& sample : samples)
        output.push_back({sample.target, sample.channel, sample.value, sample.algorithm, weight,
                          layerPriority, layerKey, sample.priority, sample.order});
}

} // namespace

bool ControllerSampleResult::success() const
{
    return !hasError(diagnostics);
}

MotionController::MotionController(const BlendPolicyRegistry& blendPolicies,
                                   const InterruptPolicyRegistry& interruptPolicies,
                                   const ChannelAlgorithmRegistry& channelAlgorithms)
    : _blendPolicies(blendPolicies),
      _interruptPolicies(interruptPolicies),
      _channelAlgorithms(channelAlgorithms)
{
    _blendPolicies.freeze();
    _interruptPolicies.freeze();
    _channelAlgorithms.freeze();
}

bool MotionController::addBinding(StateMotionBinding bindingValue)
{
    if (_configurationFrozen || !bindingValue.region || !bindingValue.state || !bindingValue.node)
        return false;
    if (binding(bindingValue.region, bindingValue.state)) return false;
    _bindings.push_back(std::move(bindingValue));
    return true;
}

bool MotionController::addTransitionSpec(TransitionSpec spec)
{
    if (_configurationFrozen || !spec.id || !spec.blendPolicy || !spec.interruptPolicy ||
        !Timing{spec.durationSeconds, spec.easing}.valid())
        return false;
    return _transitionSpecs.add(spec.id, std::move(spec));
}

bool MotionController::addBlendProfile(BlendProfile profile)
{
    if (_configurationFrozen || !profile.id) return false;
    for (const BlendProfileRule& rule : profile.rules)
        if (!std::isfinite(rule.timeScale) || rule.timeScale < 0.0 ||
            !std::isfinite(rule.weightScale) || rule.weightScale < 0.0)
            return false;
    return _profiles.add(profile.id, std::move(profile));
}

void MotionController::freezeConfiguration()
{
    _configurationFrozen = true;
    _transitionSpecs.freeze();
    _profiles.freeze();
}

const StateMotionBinding* MotionController::binding(RegionId region, StateId state) const
{
    const auto found = std::find_if(_bindings.begin(), _bindings.end(),
        [region, state](const StateMotionBinding& value) {
            return value.region == region && value.state == state;
        });
    return found == _bindings.end() ? nullptr : &*found;
}

ControllerApplyResult MotionController::initialize(const StateMachineDefinition& definition,
                                                   const StateMachineInstance& instance,
                                                   double nowSeconds)
{
    ControllerApplyResult result;
    _regions.clear();
    for (const RegionDefinition& region : definition.regions()) {
        const StateId state = instance.activeState(region.id);
        const StateMotionBinding* found = binding(region.id, state);
        if (!found) continue;
        _regions.push_back({region.id, state, found->node, nowSeconds,
                            found->layerPriority, found->layerKey, std::nullopt, {}});
    }
    return result;
}

ControllerApplyResult MotionController::apply(const StateMachineDefinition& definition,
                                              const StateMachineStepResult& step,
                                              double nowSeconds)
{
    ControllerApplyResult result;
    (void)definition;
    if (!step.committed) {
        result.success = false;
        result.diagnostics.push_back({DiagnosticSeverity::Error, "controller.uncommitted_step",
                                      "cannot apply an uncommitted state machine step", 0});
        return result;
    }
    if (step.transitions.empty()) return result;
    auto previous = _regions;
    const auto generation = _transitionGeneration;
    for (const TransitionRecord& transition : step.transitions) {
        ControllerApplyResult started = startTransition(transition, nowSeconds);

        result.diagnostics.insert(result.diagnostics.end(), started.diagnostics.begin(),
                                  started.diagnostics.end());
        if (!started.success) {
            _regions.swap(previous);
            _transitionGeneration = generation;
            result.lifecycle.clear();
            result.success = false;
            break;
        }
        result.lifecycle.insert(result.lifecycle.end(), started.lifecycle.begin(),
                                started.lifecycle.end());
    }
    return result;
}

ControllerApplyResult MotionController::startTransition(
    const TransitionRecord& transition, double nowSeconds)
{
    ControllerApplyResult result;
    const StateMotionBinding* targetBinding = binding(transition.region, transition.to);
    auto foundRegion = std::find_if(_regions.begin(), _regions.end(),
        [&](const RegionPlayback& value) { return value.region == transition.region; });
    if (!targetBinding) {
        result.success = false;
        result.diagnostics.push_back({DiagnosticSeverity::Error, "controller.missing_binding",
                                      "target state has no motion binding",
                                      transition.to.value()});
        return result;
    }
    const auto* spec = transition.transitionSpec ? _transitionSpecs.find(transition.transitionSpec) : nullptr;
    const auto reject = [&](const char* code, const char* message) {
        result.success = false;
        result.diagnostics.push_back({DiagnosticSeverity::Error, code, message, transition.transitionSpec.value()});
        return result;
    };
    if (transition.transitionSpec && !spec)
        return reject("controller.missing_transition_spec", "transition spec is not registered");
    if (spec && spec->durationSeconds > 0) {
        const auto* blend = _blendPolicies.find(spec->blendPolicy);
        const auto* interrupt = _interruptPolicies.find(spec->interruptPolicy);
        if (!blend || !blend->evaluate)
            return reject("controller.missing_blend_policy", "blend policy is not registered");
        if (!interrupt || !interrupt->decide)
            return reject("controller.missing_interrupt_policy", "interrupt policy is not registered");
        if (spec->profile && !_profiles.find(spec->profile))
            return reject("controller.missing_profile", "blend profile is not registered");
    }
    if (foundRegion == _regions.end()) {
        _regions.push_back({transition.region, transition.to, targetBinding->node, nowSeconds,
                            targetBinding->layerPriority, targetBinding->layerKey,
                            std::nullopt, {}});
        return result;
    }

    RegionPlayback& region = *foundRegion;
    if (!spec || spec->durationSeconds <= 0.0) {
        if (region.transition)
            result.lifecycle.push_back({LifecyclePhase::TransitionInterrupted, region.transition->record});
        region.queuedTransitions.clear();
        region.state = transition.to;
        region.node = targetBinding->node;
        region.nodeStartedAt = nowSeconds;
        region.layerPriority = targetBinding->layerPriority;
        region.layerKey = targetBinding->layerKey;
        region.transition.reset();
        result.lifecycle.push_back({LifecyclePhase::TransitionCompleted, transition});
        result.lifecycle.push_back({LifecyclePhase::StateFullyBlended, transition});
        return result;
    }

    MotionNodePtr sourceNode = region.node;
    double sourceStartedAt = region.nodeStartedAt;
    if (region.transition) {
        const InterruptPolicy* policy = _interruptPolicies.find(spec->interruptPolicy);
        const double activeDuration = region.transition->spec.durationSeconds;
        const double ratio = activeDuration <= 0.0
            ? 1.0
            : std::clamp((nowSeconds - region.transition->startedAt) / activeDuration, 0.0, 1.0);
        const InterruptContext context{region.transition->record.transition, transition.transition,
                                       region.transition->record.from,
                                       region.transition->record.to, transition.to, ratio};
        const InterruptDecision decision = policy->decide(context, spec->interruptConfig);
        if (decision == InterruptDecision::Queue) {
            region.queuedTransitions.push_back(transition);
            return result;
        }
        region.queuedTransitions.clear();
        if (decision == InterruptDecision::Reverse &&
            !spec->profile && !region.transition->spec.profile &&
            spec->blendPolicy == Builtin::CrossFadeBlend &&
            region.transition->spec.blendPolicy == spec->blendPolicy &&
            region.transition->spec.easing == spec->easing &&
            region.transition->record.from == transition.to &&
            region.transition->record.to == transition.from) {
            const TransitionRecord interrupted = region.transition->record;
            std::swap(region.transition->source, region.transition->target);
            std::swap(region.transition->sourceStartedAt, region.transition->targetStartedAt);
            region.transition->reversed = !region.transition->reversed;
            region.transition->record = transition;
            region.transition->spec = *spec;
            region.transition->startedAt =
                nowSeconds - (1.0 - ratio) * spec->durationSeconds;
            region.transition->previousSampleAt = nowSeconds;
            region.state = transition.to;
            region.node = region.transition->target;
            region.nodeStartedAt = region.transition->targetStartedAt;
            region.layerPriority = targetBinding->layerPriority;
            region.layerKey = targetBinding->layerKey;
            result.lifecycle.push_back({LifecyclePhase::TransitionInterrupted, interrupted});
            return result;
        }
        if (decision == InterruptDecision::ContinueFromCurrent || decision == InterruptDecision::Reverse) {
            std::vector<MarkerEvent> markers;
            std::vector<Diagnostic> diagnostics;
            SampleBuffer current = sampleRegion(region, nowSeconds, 0.0, markers, diagnostics);
            result.diagnostics.insert(result.diagnostics.end(), diagnostics.begin(), diagnostics.end());
            if (hasError(result.diagnostics)) {
                result.success = false;
                return result;
            }
            sourceNode = std::make_shared<ConstantNode>(std::move(current));
            sourceStartedAt = nowSeconds;
        }
        result.lifecycle.push_back({LifecyclePhase::TransitionInterrupted,
                                    region.transition->record});
    }

    region.state = transition.to;
    region.node = targetBinding->node;
    region.nodeStartedAt = nowSeconds;
    region.layerPriority = targetBinding->layerPriority;
    region.layerKey = targetBinding->layerKey;
    region.transition = ActiveTransition{transition, *spec, std::move(sourceNode),
        targetBinding->node, sourceStartedAt, nowSeconds, nowSeconds, nowSeconds,
        ++_transitionGeneration};
    return result;
}

SampleBuffer MotionController::sampleRegion(const RegionPlayback& region, double nowSeconds,
                                            double deltaSeconds,
                                            std::vector<MarkerEvent>& markers,
                                            std::vector<Diagnostic>& diagnostics,
                                            bool* transitionComplete) const
{
    if (!region.transition) {
        if (!region.node) return {};
        const double local = std::max(0.0, nowSeconds - region.nodeStartedAt);
        MotionSampleResult sampled = region.node->sample({local, std::max(0.0, local - deltaSeconds)});
        markers.insert(markers.end(), sampled.markerEvents.begin(), sampled.markerEvents.end());
        if (transitionComplete) *transitionComplete = false;
        return std::move(sampled.samples);
    }

    const ActiveTransition& active = *region.transition;
    const double sourceTime = std::max(0.0, nowSeconds - active.sourceStartedAt);
    const double targetTime = std::max(0.0, nowSeconds - active.targetStartedAt);
    MotionSampleResult source = active.source
        ? active.source->sample({sourceTime, std::max(0.0, sourceTime - deltaSeconds)})
        : MotionSampleResult{};
    MotionSampleResult target = active.target
        ? active.target->sample({targetTime, std::max(0.0, targetTime - deltaSeconds)})
        : MotionSampleResult{};
    markers.insert(markers.end(), source.markerEvents.begin(), source.markerEvents.end());
    markers.insert(markers.end(), target.markerEvents.begin(), target.markerEvents.end());

    const BlendProfile* profile = active.spec.profile ? _profiles.find(active.spec.profile) : nullptr;
    if (active.spec.profile && !profile) {
        diagnostics.push_back({DiagnosticSeverity::Error, "controller.missing_profile",
                               "blend profile is not registered", active.spec.profile.value()});
        return {};
    }
    TransitionBlendContext context{active.record.transition, active.record.from,
        active.record.to, &source.samples, &target.samples, nullptr,
        std::max(0.0, nowSeconds - active.startedAt), active.spec.durationSeconds,
        deltaSeconds, 1.0, 0.0, active.generation, profile, nullptr};
    context.reversed = active.reversed;
    bool complete = false;
    std::vector<Contribution> contributions = makeTransitionContributions(
        context, active.spec, _blendPolicies, region.layerPriority, region.layerKey,
        diagnostics, &complete);
    if (transitionComplete) *transitionComplete = complete;
    Mixer mixer(_channelAlgorithms);
    MixResult mixed = mixer.resolve({}, std::move(contributions));
    diagnostics.insert(diagnostics.end(), mixed.diagnostics.begin(), mixed.diagnostics.end());
    return std::move(mixed.samples);
}

ControllerSampleResult MotionController::sample(double nowSeconds, double deltaSeconds,
                                                const SampleBuffer& base)
{
    ControllerSampleResult result;
    std::vector<Contribution> all;
    std::vector<std::pair<std::size_t, TransitionRecord>> completed;

    for (std::size_t index = 0; index < _regions.size(); ++index) {
        RegionPlayback& region = _regions[index];
        bool transitionComplete = false;
        SampleBuffer samples = sampleRegion(region, nowSeconds, deltaSeconds, result.markers,
                                            result.diagnostics, &transitionComplete);
        appendSamplesAsContributions(samples, 1.0, region.layerPriority, region.layerKey, all);
        if (transitionComplete && region.transition)
            completed.emplace_back(index, region.transition->record);
    }

    if (hasError(result.diagnostics)) return result;
    Mixer mixer(_channelAlgorithms);
    MixResult mixed = mixer.resolve(base, std::move(all));
    result.diagnostics.insert(result.diagnostics.end(), mixed.diagnostics.begin(),
                              mixed.diagnostics.end());
    result.samples = std::move(mixed.samples);
    if (hasError(result.diagnostics)) return result;

    for (const auto& [index, record] : completed) {
        RegionPlayback& region = _regions[index];
        region.transition.reset();
        result.lifecycle.push_back({LifecyclePhase::TransitionCompleted, record});
        result.lifecycle.push_back({LifecyclePhase::StateFullyBlended, record});
        if (!region.queuedTransitions.empty()) {
            const TransitionRecord queued = region.queuedTransitions.front();
            region.queuedTransitions.pop_front();
            ControllerApplyResult started = startTransition(queued, nowSeconds);
            result.diagnostics.insert(result.diagnostics.end(), started.diagnostics.begin(),
                                      started.diagnostics.end());
            result.lifecycle.insert(result.lifecycle.end(), started.lifecycle.begin(),
                                    started.lifecycle.end());
        }
    }
    return result;
}

} // namespace OneMotion
