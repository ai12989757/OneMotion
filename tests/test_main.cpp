#include "OneMotion/one_motion.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <limits>

namespace {

int failures = 0;

void check(bool condition, const char* expression, int line)
{
    if (condition) return;
    std::cerr << "FAIL line " << line << ": " << expression << '\n';
    ++failures;
}

#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)

template <class T>
bool near(T left, T right, double epsilon = 1e-9)
{
    return std::abs(static_cast<double>(left - right)) <= epsilon;
}

using namespace OneMotion;

constexpr RegionId MainRegion = makeId<RegionId>("test.region.main");
constexpr StateId Idle = makeId<StateId>("test.state.idle");
constexpr StateId Hover = makeId<StateId>("test.state.hover");
constexpr StateId Pressed = makeId<StateId>("test.state.pressed");
constexpr EventId Enter = makeId<EventId>("test.event.enter");
constexpr EventId Leave = makeId<EventId>("test.event.leave");
constexpr EventId Press = makeId<EventId>("test.event.press");
constexpr ParameterId Enabled = makeId<ParameterId>("test.parameter.enabled");
constexpr ParameterId Count = makeId<ParameterId>("test.parameter.count");
constexpr AliasId Interactive = makeId<AliasId>("test.alias.interactive");
constexpr ConditionOpcodeId IsEven = makeId<ConditionOpcodeId>("test.condition.is-even");
constexpr ActionTypeId Observe = makeId<ActionTypeId>("test.action.observe");
constexpr TransitionSpecId FadeSpec = makeId<TransitionSpecId>("test.transition.fade");
constexpr TransitionSpecId ReverseSpec = makeId<TransitionSpecId>("test.transition.reverse");

StateMachineDocument makeStateDocument()
{
    StateMachineDocument document;
    StateDefinition idle{Idle, "idle", makeId<StatePayloadId>("motion.idle")};
    StateDefinition hover{Hover, "hover", makeId<StatePayloadId>("motion.hover")};
    StateDefinition pressed{Pressed, "pressed", makeId<StatePayloadId>("motion.pressed")};
    hover.onEnter.push_back({Observe, scalarValue(1.0)});
    document.regions.push_back({MainRegion, "main", Idle, 10,
                                {std::move(idle), std::move(hover), std::move(pressed)}});
    document.aliases.push_back({Interactive, MainRegion, {Idle, Hover}, false});
    document.transitions.push_back({makeId<TransitionId>("transition.enter"), MainRegion,
        TransitionSource::fromState(Idle), Enter,
        Condition::compare(Enabled, CompareOperation::Equal, true), Hover, 10, FadeSpec});
    document.transitions.push_back({makeId<TransitionId>("transition.press"), MainRegion,
        TransitionSource::fromAlias(Interactive), Press, Condition::custom(IsEven), Pressed, 5,
        FadeSpec});
    document.transitions.push_back({makeId<TransitionId>("transition.leave"), MainRegion,
        TransitionSource::fromState(Hover), Leave, Condition::always(), Idle, 9, ReverseSpec});
    return document;
}

ConditionRegistry makeConditions()
{
    ConditionRegistry conditions;
    ConditionOpcode even;
    even.evaluate = [](std::span<const std::byte>, const ConditionContext& context) {
        const ParameterValue* value = context.parameters.find(Count);
        const auto* integer = value ? std::get_if<std::int64_t>(value) : nullptr;
        return integer && (*integer % 2 == 0);
    };
    CHECK(conditions.add(IsEven, std::move(even)));
    conditions.freeze();
    return conditions;
}

void testIdsAndValues()
{
    constexpr StateId first = makeId<StateId>("same.text");
    constexpr StateId second = makeId<StateId>("same.text");
    constexpr EventId event = makeId<EventId>("same.text");
    CHECK(first == second);
    CHECK(first.value() == event.value());
    CHECK(first);
    CHECK(!StateId{});
    const Value value = scalarValue(3.5);
    CHECK(value.type() == Builtin::ScalarValue);
    CHECK(asScalar(value).has_value() && near(*asScalar(value), 3.5));
}

void testStateMachine()
{
    ConditionRegistry missingConditions;
    missingConditions.freeze();
    CHECK(!compileStateMachine(makeStateDocument(), missingConditions).success());

    ConditionRegistry conditions = makeConditions();
    StateMachineCompileResult compiled = compileStateMachine(makeStateDocument(), conditions);
    CHECK(compiled.success());
    CHECK(compiled.diagnostics.empty());
    StateMachineInstance machine(compiled.definition, conditions);
    CHECK(machine.valid());
    CHECK(machine.activeState(MainRegion) == Idle);

    ParameterSnapshot parameters;
    parameters.set(Enabled, true);
    parameters.set(Count, std::int64_t{4});
    const Event enter{Enter, {}};
    StateMachineStepResult entered = machine.process(std::span<const Event>(&enter, 1), parameters);
    CHECK(entered.committed && entered.changed);
    CHECK(machine.activeState(MainRegion) == Hover);
    CHECK(entered.transitions.size() == 1);
    CHECK(entered.transitions.front().transitionSpec == FadeSpec);
    CHECK(entered.actions.size() == 1);

    const StateMachineSnapshot hoverSnapshot = machine.snapshot();
    const Event press{Press, {}};
    StateMachineStepResult pressed = machine.process(std::span<const Event>(&press, 1), parameters);
    CHECK(pressed.committed && pressed.changed);
    CHECK(machine.activeState(MainRegion) == Pressed);
    CHECK(machine.restore(hoverSnapshot));
    CHECK(machine.activeState(MainRegion) == Hover);

    parameters.set(Count, std::int64_t{3});
    StateMachineStepResult rejected = machine.process(std::span<const Event>(&press, 1), parameters);
    CHECK(rejected.committed && !rejected.changed);
    CHECK(machine.activeState(MainRegion) == Hover);
}

void testStateMachineRollback()
{
    ConditionRegistry conditions;
    conditions.freeze();
    constexpr StateId A = makeId<StateId>("cycle.a");
    constexpr StateId B = makeId<StateId>("cycle.b");
    StateMachineDocument document;
    document.initialEvaluation = InitialEvaluationPolicy::EvaluateImmediately;
    document.maxTransitionsPerTick = 1;
    document.regions.push_back({MainRegion, "cycle", A, 0, {{A, "a"}, {B, "b"}}});
    document.transitions.push_back({makeId<TransitionId>("cycle.a-b"), MainRegion,
        TransitionSource::fromState(A), {}, Condition::always(), B});
    document.transitions.push_back({makeId<TransitionId>("cycle.b-a"), MainRegion,
        TransitionSource::fromState(B), {}, Condition::always(), A});
    StateMachineCompileResult compiled = compileStateMachine(document, conditions);
    CHECK(compiled.success());
    StateMachineInstance machine(compiled.definition, conditions);
    const ParameterSnapshot parameters;
    StateMachineStepResult result = machine.process({}, parameters);
    CHECK(!result.committed);
    CHECK(!result.diagnostics.empty());
    CHECK(machine.activeState(MainRegion) == A);
    CHECK(machine.generation() == 0);
}

MotionNodePtr makeConstantClip(double value, EventId marker = {})
{
    Clip clip;
    clip.durationSeconds = 2.0;
    ScalarTrack track;
    track.target = makeId<TargetId>("target.panel");
    track.channel = makeId<ChannelId>("channel.opacity");
    track.keys = {{0.0, value}, {2.0, value}};
    clip.tracks.push_back(std::move(track));
    if (marker) clip.markers.push_back({0.5, marker, {}});
    AnimationCompileResult compiled = compileClip(std::move(clip));
    CHECK(compiled.success());
    return compiled.node;
}

void testAnimation()
{
    Clip clip;
    clip.durationSeconds = 1.0;
    ScalarTrack track;
    track.target = makeId<TargetId>("target.item");
    track.channel = makeId<ChannelId>("channel.x");
    track.keys = {{0.0, 0.0}, {1.0, 10.0}};
    clip.tracks.push_back(std::move(track));
    constexpr EventId Middle = makeId<EventId>("marker.middle");
    clip.markers.push_back({0.5, Middle, {}});
    AnimationCompileResult compiled = compileClip(std::move(clip));
    CHECK(compiled.success());
    MotionSampleResult sampled = compiled.node->sample({0.5, 0.4});
    CHECK(sampled.samples.size() == 1);
    CHECK(near(*asScalar(sampled.samples.front().value), 5.0));
    CHECK(sampled.markerEvents.size() == 1 && sampled.markerEvents.front().event == Middle);
    Clip looping;
    looping.durationSeconds=1; looping.iterations=0; looping.direction=PlaybackDirection::Alternate;
    ScalarTrack repeated;
    repeated.target=makeId<TargetId>("target.loop"); repeated.channel=makeId<ChannelId>("channel.loop");
    repeated.keys={{0,0},{1,10}}; looping.tracks.push_back(repeated);
    auto infinite=compileClip(looping);
    CHECK(infinite.success());
    auto at=infinite.node->sample({1.5,1.0});
    CHECK(!at.complete && near(*asScalar(at.samples.front().value),5.0));
    at=infinite.node->sample({2.0,1.5});
    CHECK(!at.complete && near(*asScalar(at.samples.front().value),0.0));
    at=infinite.node->sample({1e100,0});
    CHECK(!at.complete && std::isfinite(*asScalar(at.samples.front().value)));
    looping.iterations=2;
    auto finite=compileClip(looping);
    at=finite.node->sample({2.0,0});
    CHECK(at.complete && near(*asScalar(at.samples.front().value),0.0));
    looping.durationSeconds=1e-300; looping.iterations=0; looping.tracks.front().keys.back().timeSeconds=1e-300;
    auto shortPeriod=compileClip(looping);
    CHECK(shortPeriod.success());
    at=shortPeriod.node->sample({1e100,0});
    CHECK(!at.complete && std::isfinite(*asScalar(at.samples.front().value)));
    looping.playbackRate=std::numeric_limits<double>::max();
    CHECK(!compileClip(looping).success());
}

struct Vec2 {
    double x = 0.0;
    double y = 0.0;
};

constexpr ValueTypeId Vec2Type = makeId<ValueTypeId>("test.value.vec2");
constexpr ChannelAlgorithmId Vec2Lerp =
    makeId<ChannelAlgorithmId>("test.channel.vec2-lerp");

void testMixerExtension()
{
    ChannelAlgorithmRegistry algorithms = makeBuiltinChannelAlgorithms();
    ChannelAlgorithm vectorAlgorithm;
    vectorAlgorithm.valueType = Vec2Type;
    vectorAlgorithm.apply = [](const Value& current, const Value& incoming, double weight,
                               std::vector<Diagnostic>&) -> std::optional<Value> {
        const auto a = current.readPod<Vec2>(Vec2Type);
        const auto b = incoming.readPod<Vec2>(Vec2Type);
        if (!a || !b) return std::nullopt;
        const double t = std::clamp(weight, 0.0, 1.0);
        return Value::fromPod(Vec2Type,
            Vec2{a->x + (b->x - a->x) * t, a->y + (b->y - a->y) * t});
    };
    CHECK(algorithms.add(Vec2Lerp, std::move(vectorAlgorithm)));
    CHECK(algorithms.setDefault(Vec2Type, Vec2Lerp));
    algorithms.freeze();
    CHECK(!algorithms.add(makeId<ChannelAlgorithmId>("late"), {}));

    const TargetId target = makeId<TargetId>("target.vector");
    const ChannelId channel = makeId<ChannelId>("channel.position");
    SampleBuffer base{{target, channel, Value::fromPod(Vec2Type, Vec2{0.0, 0.0}),
                       Vec2Lerp}};
    std::vector<Contribution> contributions{{target, channel,
        Value::fromPod(Vec2Type, Vec2{10.0, 20.0}), Vec2Lerp, 0.25}};
    MixResult mixed = Mixer(algorithms).resolve(base, std::move(contributions));
    CHECK(mixed.success());
    CHECK(mixed.samples.size() == 1);
    const auto value = mixed.samples.front().value.readPod<Vec2>(Vec2Type);
    CHECK(value.has_value());
    CHECK(near(value->x, 2.5) && near(value->y, 5.0));
}

class TestNode final : public MotionNode {
public:
    double durationSeconds() const override { return 0.0; }
    MotionSampleResult sample(const MotionSampleContext&) const override
    {
        return {{{makeId<TargetId>("custom.target"), makeId<ChannelId>("custom.channel"),
                  scalarValue(42.0)}}, {}, true};
    }
};

void testMotionNodeRegistry()
{
    constexpr MotionNodeTypeId TestType = makeId<MotionNodeTypeId>("test.node.constant");
    MotionNodeRegistry registry;
    MotionNodeType type;
    type.compile = [](std::span<const std::byte>, std::vector<Diagnostic>&) {
        return std::make_shared<TestNode>();
    };
    CHECK(registry.add(TestType, std::move(type)));
    registry.freeze();
    const MotionNodeType* found = registry.find(TestType);
    CHECK(found && found->compile);
    std::vector<Diagnostic> diagnostics;
    MotionNodePtr node = found->compile({}, diagnostics);
    CHECK(node && diagnostics.empty());
    CHECK(near(*asScalar(node->sample({}).samples.front().value), 42.0));
}

void testBlendPolicyExtension()
{
    constexpr BlendPolicyId Custom = makeId<BlendPolicyId>("test.blend.75-percent");
    BlendPolicyRegistry policies = makeBuiltinBlendPolicies();
    BlendPolicy policy;
    policy.evaluate = [](const TransitionBlendContext&, std::span<const std::byte>,
                         std::vector<Diagnostic>&) {
        return TransitionBlendResult{0.25, 0.75, {}, false, false};
    };
    CHECK(policies.add(Custom, std::move(policy)));
    policies.freeze();
    SampleBuffer source{{makeId<TargetId>("blend.target"), makeId<ChannelId>("blend.value"),
                         scalarValue(0.0)}};
    SampleBuffer target{{makeId<TargetId>("blend.target"), makeId<ChannelId>("blend.value"),
                         scalarValue(10.0)}};
    TransitionSpec spec;
    spec.id = FadeSpec;
    spec.blendPolicy = Custom;
    spec.interruptPolicy = Builtin::InterruptReplace;
    spec.durationSeconds = 1.0;
    TransitionBlendContext context;
    context.source = &source;
    context.target = &target;
    std::vector<Diagnostic> diagnostics;
    std::vector<Contribution> contributions = makeTransitionContributions(
        context, spec, policies, 0, 0, diagnostics);
    ChannelAlgorithmRegistry algorithms = makeBuiltinChannelAlgorithms();
    algorithms.freeze();
    MixResult mixed = Mixer(algorithms).resolve({}, std::move(contributions));
    CHECK(mixed.success() && diagnostics.empty());
    CHECK(near(*asScalar(mixed.samples.front().value), 7.5));
}

void testController()
{
    ConditionRegistry conditions = makeConditions();
    StateMachineCompileResult compiled = compileStateMachine(makeStateDocument(), conditions);
    CHECK(compiled.success());
    StateMachineInstance machine(compiled.definition, conditions);

    BlendPolicyRegistry blends = makeBuiltinBlendPolicies();
    InterruptPolicyRegistry interrupts = makeBuiltinInterruptPolicies();
    ChannelAlgorithmRegistry algorithms = makeBuiltinChannelAlgorithms();
    blends.freeze();
    interrupts.freeze();
    algorithms.freeze();

    MotionController controller(blends, interrupts, algorithms);
    CHECK(controller.addBinding({MainRegion, Idle, makeConstantClip(0.0), 0, 10}));
    CHECK(controller.addBinding({MainRegion, Hover, makeConstantClip(10.0), 0, 10}));
    CHECK(controller.addBinding({MainRegion, Pressed, makeConstantClip(20.0), 0, 10}));
    CHECK(controller.addTransitionSpec({FadeSpec, Builtin::CrossFadeBlend,
                                        Builtin::InterruptContinue, 1.0}));
    controller.freezeConfiguration();
    CHECK(controller.initialize(*compiled.definition, machine, 0.0).success);

    ParameterSnapshot parameters;
    parameters.set(Enabled, true);
    parameters.set(Count, std::int64_t{4});
    const Event enter{Enter, {}};
    StateMachineStepResult step = machine.process(std::span<const Event>(&enter, 1), parameters);
    CHECK(step.committed && step.changed);
    CHECK(controller.apply(*compiled.definition, step, 0.0).success);

    ControllerSampleResult middle = controller.sample(0.5, 0.5);
    CHECK(middle.success());
    CHECK(middle.samples.size() == 1);
    CHECK(near(*asScalar(middle.samples.front().value), 5.0));

    const Event press{Press, {}};
    StateMachineStepResult interruptedStep =
        machine.process(std::span<const Event>(&press, 1), parameters);
    CHECK(interruptedStep.committed && interruptedStep.changed);
    ControllerApplyResult interrupted =
        controller.apply(*compiled.definition, interruptedStep, 0.5);
    CHECK(interrupted.success);
    CHECK(interrupted.lifecycle.size() == 1);
    CHECK(interrupted.lifecycle.front().phase == LifecyclePhase::TransitionInterrupted);

    ControllerSampleResult continued = controller.sample(1.0, 0.5);
    CHECK(continued.success());
    CHECK(near(*asScalar(continued.samples.front().value), 12.5));

    ControllerSampleResult completed = controller.sample(1.5, 0.5);
    CHECK(completed.success());
    CHECK(near(*asScalar(completed.samples.front().value), 20.0));
    CHECK(completed.lifecycle.size() == 2);
    CHECK(completed.lifecycle.back().phase == LifecyclePhase::StateFullyBlended);
}

void testControllerReverse()
{
    ConditionRegistry conditions = makeConditions();
    StateMachineCompileResult compiled = compileStateMachine(makeStateDocument(), conditions);
    CHECK(compiled.success());
    StateMachineInstance machine(compiled.definition, conditions);
    BlendPolicyRegistry blends = makeBuiltinBlendPolicies();
    InterruptPolicyRegistry interrupts = makeBuiltinInterruptPolicies();
    ChannelAlgorithmRegistry algorithms = makeBuiltinChannelAlgorithms();
    blends.freeze();
    interrupts.freeze();
    algorithms.freeze();

    MotionController controller(blends, interrupts, algorithms);
    CHECK(controller.addBinding({MainRegion, Idle, makeConstantClip(0.0), 0, 10}));
    CHECK(controller.addBinding({MainRegion, Hover, makeConstantClip(10.0), 0, 10}));
    CHECK(controller.addTransitionSpec({FadeSpec, Builtin::CrossFadeBlend,
                                        Builtin::InterruptReplace, 1.0}));
    CHECK(controller.addTransitionSpec({ReverseSpec, Builtin::CrossFadeBlend,
                                        Builtin::InterruptReverse, 1.0}));
    controller.freezeConfiguration();
    CHECK(controller.initialize(*compiled.definition, machine, 0.0).success);

    ParameterSnapshot parameters;
    parameters.set(Enabled, true);
    parameters.set(Count, std::int64_t{4});
    const Event enter{Enter, {}};
    StateMachineStepResult entering =
        machine.process(std::span<const Event>(&enter, 1), parameters);
    CHECK(controller.apply(*compiled.definition, entering, 0.0).success);
    ControllerSampleResult quarter = controller.sample(0.25, 0.25);
    CHECK(quarter.success());
    CHECK(near(*asScalar(quarter.samples.front().value), 2.5));

    const Event leave{Leave, {}};
    StateMachineStepResult leaving =
        machine.process(std::span<const Event>(&leave, 1), parameters);
    ControllerApplyResult reversed = controller.apply(*compiled.definition, leaving, 0.25);
    CHECK(reversed.success);
    CHECK(reversed.lifecycle.size() == 1);
    ControllerSampleResult continuous = controller.sample(0.25, 0.0);
    CHECK(continuous.success());
    CHECK(near(*asScalar(continuous.samples.front().value), 2.5));
    ControllerSampleResult returned = controller.sample(0.5, 0.25);
    CHECK(returned.success());
    CHECK(near(*asScalar(returned.samples.front().value), 0.0));
}

} // namespace

int main()
{
    testIdsAndValues();
    testStateMachine();
    testStateMachineRollback();
    testAnimation();
    testMixerExtension();
    testMotionNodeRegistry();
    testBlendPolicyExtension();
    testController();
    testControllerReverse();

    if (failures != 0) {
        std::cerr << failures << " test(s) failed\n";
        return 1;
    }
    std::cout << "OneMotion tests passed\n";
    return 0;
}
