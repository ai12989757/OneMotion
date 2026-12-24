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

void _test_marker_intervals()
{
    Clip clip;
    clip.durationSeconds = 1;
    clip.iterations = 3;
    ScalarTrack track;
    track.target = makeId<TargetId>("target.marker");
    track.channel = makeId<ChannelId>("channel.marker");
    track.keys = {{0, 0}, {1, 1}};
    clip.tracks.push_back(track);
    clip.markers = {{0, Enter, {}}, {0.25, Press, {}}, {1, Leave, {}}};
    const auto events = [&](double previous, double now) {
        auto sampled = compileClip(clip).node->sample({now, previous});
        std::vector<EventId> result;
        for (const auto& marker : sampled.markerEvents) result.push_back(marker.event);
        return result;
    };
    CHECK(events(0.9, 1.25) == std::vector<EventId>({Leave, Enter, Press}));
    CHECK(events(1.25, 3.5) == std::vector<EventId>({Leave, Enter, Press, Leave}));
    CHECK(events(3, 4).empty());
    clip.direction = PlaybackDirection::Reverse;
    CHECK(events(0.5, 1.75) == std::vector<EventId>({Press, Enter, Leave, Press}));
    clip.direction = PlaybackDirection::Alternate;
    CHECK(events(0, 2.25) == std::vector<EventId>({Press, Leave, Press, Enter, Press}));
    clip.playbackRate = 2;
    CHECK(events(0.5, 1.0) == std::vector<EventId>({Press, Enter}));
    CHECK(events(1, 0).empty());
    clip.iterations = 0;
    const auto skipped = compileClip(clip).node->sample({1e100, 0, 7});
    CHECK(skipped.markersTruncated && skipped.markerEvents.size() == 7);
}

void _test_tween()
{
    Tween<double> tween;
    const Timing linear{1};
    tween.transitionTo(10, linear, 100);
    CHECK(near(tween.sample(350), 2.5));
    tween.transitionTo(20, linear, 600);
    CHECK(near(tween.value(), 5.0));
    CHECK(near(tween.sample(1100), 12.5));
    tween.restore();
    CHECK(!tween.running() && near(tween.value(), 5.0));
    tween.play(0, 8, {1, Interpolation::EaseInCubic}, 1200);
    tween.transitionTo(0, linear, 1700, InterruptDecision::Reverse);
    CHECK(near(tween.value(), 1.0));
    CHECK(near(tween.sample(1950), 0.125));
    tween.reverse(1950);
    CHECK(near(tween.sample(2200), 1.0));
    CHECK(near(tween.sample(2700), 8.0) && !tween.running());
    tween.play(0, 10, linear, 3000);
    tween.transitionTo(20, linear, 3250, InterruptDecision::Queue);
    tween.transitionTo(30, linear, 3260, InterruptDecision::Queue);
    CHECK(near(tween.sample(5500), 25.0));
    tween.finish();
    CHECK(near(tween.value(), 30.0) && !tween.running());
    tween.transitionTo(40, {}, 6000);
    CHECK(near(tween.value(), 40.0) && !tween.running());
    tween.play(10, 20, linear, 7000, InterruptDecision::Replace, 500);
    CHECK(near(tween.sample(7200), 10.0));
    tween.resume(7200);
    CHECK(near(tween.sample(7700), 15.0));
    tween.cancel();
    CHECK(near(tween.sample(9200), 15.0) && !tween.running());
    tween.play(0, 1, linear, 9300, InterruptDecision::Replace, 100);
    CHECK(near(tween.sample(9900), 0.5));
    bool rejected = false;
    try { tween.transitionTo(3, {-1}, 9950); } catch (const std::invalid_argument&) { rejected = true; }
    CHECK(rejected && tween.running() && near(tween.target(), 1.0));
    CHECK(near(tween.sample(10400), 1.0));
    CHECK(Easing(Interpolation::Spring).sample(0.3) > 1);
    CHECK(Easing(Interpolation::CriticalDamping).sample(0.5) < 1);
    Tween<double>::Path path{{{0.2, 2}, {0.4, 2}, {0.6, 8}}};
    const Timing curved{1, Interpolation::EaseInQuad};
    tween.play(0, 10, curved, 11000, InterruptDecision::Replace, 500, path);
    CHECK(near(tween.sample(11100), 0.0));
    tween.resume(11100);
    CHECK(near(tween.sample(11200), 0.5));
    CHECK(near(tween.sample(11400), 2.0));
    CHECK(near(tween.sample(11600), 3.5));
    tween.transitionTo(0, linear, 11600, InterruptDecision::Reverse);
    CHECK(near(tween.sample(11800), 2.0));
    tween.reverse(11800);
    CHECK(near(tween.sample(12000), 3.5));
    CHECK(near(tween.sample(12500), 10.0) && !tween.running());
    path.reversed = true;
    tween.transitionTo(0, curved, 13000, InterruptDecision::Reverse, path);
    CHECK(near(tween.sample(13500), 3.5));
    CHECK(near(tween.sample(13900), 0.5));
    path.reversed = false;
    tween.transitionTo(10, curved, 13900, InterruptDecision::Queue, path);
    CHECK(near(tween.sample(14500), 3.5));
    bool invalidPath = false;
    path.via[0].at = path.via[1].at;
    try { tween.transitionTo(0, linear, 14500, InterruptDecision::Replace, path); }
    catch (const std::invalid_argument&) { invalidPath = true; }
    CHECK(invalidPath && near(tween.sample(15000), 10.0));
    tween.transitionTo(0, linear, 15000);
    CHECK(near(tween.sample(15500), 5.0));
    Tween<double>::Path segments{{{.25, 4, Interpolation::Step}, {.5, 6, Interpolation::EaseInQuad}}};
    tween.play(0, 10, Timing{1, Interpolation::Linear}, 16000, InterruptDecision::Replace, 0, segments);
    CHECK(near(tween.sample(16125), 2.0) && near(tween.sample(16375), 4.0));
    CHECK(near(tween.sample(16500), 6.0) && near(tween.sample(16750), 7.0));
    tween.reverse(16750);
    CHECK(near(tween.sample(17125), 4.0) && near(tween.sample(17500), 0.0));
    segments.reversed = true;
    tween.play(10, 0, Timing{1, Interpolation::Linear}, 18000, InterruptDecision::Replace, 0, segments);
    CHECK(near(tween.sample(18250), 7.0) && near(tween.sample(18625), 4.0));
    segments.via[0].outgoing = Easing{-1, 0, 1, 1};
    bool invalidCurve = false;
    try { tween.transitionTo(1, linear, 18625, InterruptDecision::Replace, segments); }
    catch (const std::invalid_argument&) { invalidCurve = true; }
    CHECK(invalidCurve && near(tween.sample(19000), 0.0));
    Tween<double>::Path enter{{}, false, true}, leave{{}, false, false};
    tween.play(14, 0, curved, 20000, InterruptDecision::Reverse, 0, enter);
    auto intermediate = tween.sample(20200);
    tween.play(0, -10, linear, 20300, InterruptDecision::Reverse, 0, leave);
    CHECK(near(tween.sample(20400), intermediate));
    tween.play(14, 0, curved, 20400, InterruptDecision::Reverse, 0, enter);
    CHECK(near(tween.sample(21200), 0.0) && !tween.running());
    tween.play(0, -10, curved, 22000, InterruptDecision::Reverse, 0, leave);
    CHECK(near(tween.sample(23000), -10.0));
    Tween<double>::Path burst{{{1. / 800, 1}, {4. / 800, 0}}};
    tween.play(0, 0, {.8, Interpolation::Step}, 24000, InterruptDecision::Replace, 0, burst);
    CHECK(near(tween.sample(24000), 0.0) && tween.nextWakeMs() == 24001);
    CHECK(near(tween.sample(24001), 1.0) && tween.nextWakeMs() == 24004);
    CHECK(near(tween.sample(24004), 0.0));
    tween.reverse(24004);
    CHECK(near(tween.sample(24005), 1.0));
    Tween<double>::Path step{{{54. / 310, 1}}};
    tween.play(0, 1, {.31, Interpolation::Step}, 25000, InterruptDecision::Replace, 0, step);
    CHECK(near(tween.sample(25040), 0.0) && tween.nextWakeMs() == 25054);
    CHECK(near(tween.sample(25054), 1.0));
    step.reversed = true;
    tween.play(1, 0, {.31, Interpolation::Step}, 26000, InterruptDecision::Replace, 0, step);
    CHECK(near(tween.sample(26248), 1.0) && tween.nextWakeMs() == 26256);
    CHECK(near(tween.sample(26256), 1.0) && tween.nextWakeMs() == 26257);
    CHECK(near(tween.sample(26257), 0.0));
    step.reversed = false;
    step.via[0].at = 54.25 / 310;
    tween.play(0, 1, {.31, Interpolation::Step}, 27000, InterruptDecision::Replace, 0, step);
    CHECK(near(tween.sample(27040), 0.0) && tween.nextWakeMs() == 27055);
    CHECK(near(tween.sample(27054), 0.0) && near(tween.sample(27055), 1.0));
    Tween<std::array<float, 4>> color;
    color.transitionTo({1, 0, 0.5f, 1}, linear, 0);
    CHECK(near(color.sample(500)[2], 0.25f));
    Tween<std::array<std::uint8_t, 2>> bytes;
    bytes.play({0, 255}, {255, 0}, {1, Interpolation::Spring}, 0);
    CHECK(bytes.sample(300)[0] == 255 && bytes.value()[1] == 0);
    Tween<double, Bounded<LinearInterpolation>> opacity;
    opacity.transitionTo(1, {1, Interpolation::Spring}, 0);
    CHECK(near(opacity.sample(300), 1.0));
    Tween<Vec2, Fields<&Vec2::x, &Vec2::y>> point;
    point.play({0, 1}, {10, 21}, linear, 100);
    CHECK(near(point.sample(350).y, 6.0));
}

void _test_value_tracks()
{
    Clip clip;
    clip.durationSeconds = 1;
    ValueTrack track;
    track.target = makeId<TargetId>("target.vector");
    track.channel = makeId<ChannelId>("channel.position");
    track.algorithm = Vec2Lerp;
    track.interpolate = valueInterpolator<Vec2>(Vec2Type, Fields<&Vec2::x, &Vec2::y>{});
    track.keys = {{0, Value::fromPod(Vec2Type, Vec2{2, 4}), Interpolation::EaseInQuad},
                  {1, Value::fromPod(Vec2Type, Vec2{10, 20})}};
    clip.valueTracks.push_back(track);
    ClipPlayer player;
    auto compiled = player.prepare(clip, 100);
    CHECK(compiled.success());
    player.play(compiled.node, 100);
    CHECK(player.due(100));
    auto first = player.sample(100);
    CHECK(!first.complete && player.nextWakeMs() == 116);
    compiled = player.prepare(clip, 600, true);
    player.play(compiled.node, 600);
    auto current = player.sample(600).samples.front().value.readPod<Vec2>(Vec2Type);
    CHECK(current && near(current->x, 4.0) && near(current->y, 8.0));
    CHECK(!player.sample(1598).complete && player.nextWakeMs() == 1600);
    CHECK(player.sample(1600).complete && !player.nextWakeMs());
    clip.playbackRate = 4;
    clip.iterations = 2;
    auto repeated = compileClip(clip).node;
    CHECK(repeated->playbackSeconds() == 0.5);
    player.play(repeated, 2000);
    CHECK(!player.sample(2499).complete && player.nextWakeMs() == 2500);
    CHECK(player.sample(2500).complete);
    clip.iterations = 0;
    CHECK(!compileClip(clip).node->playbackSeconds());
    clip.valueTracks.front().keys.back().value = scalarValue(1);
    CHECK(!compileClip(clip).success());
}

void _test_blend_channels()
{
    const auto algorithms = makeBuiltinChannelAlgorithms();
    const auto policies = makeBuiltinBlendPolicies();
    const auto target = makeId<TargetId>("target.fade");
    const auto x = makeId<ChannelId>("channel.x");
    const auto y = makeId<ChannelId>("channel.y");
    const Mixer mixer(algorithms);
    CHECK(mixer.resolve({}, {{target, x, scalarValue(9), Builtin::Replace, 0}}).samples.empty());
    const auto partial = mixer.resolve({}, {{target, x, scalarValue(8), Builtin::Replace, 0.25}});
    CHECK(near(*asScalar(partial.samples.front().value), 2.0));
    CHECK(!mixer.resolve({}, {{target, x, scalarValue(8), makeId<ChannelAlgorithmId>("unknown")}}).success());
    SampleBuffer source{{target, x, scalarValue(10)}};
    SampleBuffer dest{{target, x, scalarValue(20)}, {target, y, scalarValue(8)}};
    TransitionSpec spec;
    spec.durationSeconds = 1;
    spec.easing = Interpolation::EaseInQuad;
    BlendProfile profile;
    BlendProfileRule slow;
    slow.selector.channel = y;
    slow.timeScale = 0.5;
    profile.rules.push_back(slow);
    TransitionBlendContext context;
    context.source = &source;
    context.target = &dest;
    context.profile = &profile;
    bool done = false;
    const auto blend = [&](double time) {
        context.elapsedSeconds = time;
        std::vector<Diagnostic> diagnostics;
        auto result = mixer.resolve({}, makeTransitionContributions(context, spec, policies, 0, 0, diagnostics, &done));
        CHECK(result.success() && diagnostics.empty());
        return result.samples;
    };
    CHECK(blend(0).size() == 1);
    const auto samples = blend(0.5);
    CHECK(samples.size() == 2);
    for (const auto& sample : samples)
        CHECK(near(*asScalar(sample.value), sample.channel == x ? 12.5 : 0.5));
    blend(1.0);
    CHECK(!done);
    blend(2.0);
    CHECK(done);
}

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

    StateMachineStepResult invalid;
    invalid.committed = true;
    invalid.transitions = {{{}, MainRegion, Hover, Pressed, {}, {}},
                           {{}, MainRegion, Pressed, makeId<StateId>("missing"), {}, {}}};
    const auto failed = controller.apply(*compiled.definition, invalid, 0.4);
    CHECK(!failed.success && failed.lifecycle.empty());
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

void testControllerReverse(Interpolation interpolation)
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
    TransitionSpec spec;
    spec.id = FadeSpec;
    spec.durationSeconds = 1;
    spec.easing = interpolation;
    CHECK(controller.addTransitionSpec(spec));
    spec.id = ReverseSpec;
    spec.interruptPolicy = Builtin::InterruptReverse;
    CHECK(controller.addTransitionSpec(spec));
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
    const double expected = interpolation == Interpolation::Linear ? 2.5 : 0.625;
    CHECK(near(*asScalar(quarter.samples.front().value), expected));

    const Event leave{Leave, {}};
    StateMachineStepResult leaving =
        machine.process(std::span<const Event>(&leave, 1), parameters);
    ControllerApplyResult reversed = controller.apply(*compiled.definition, leaving, 0.25);
    CHECK(reversed.success);
    CHECK(reversed.lifecycle.size() == 1);
    ControllerSampleResult continuous = controller.sample(0.25, 0.0);
    CHECK(continuous.success());
    CHECK(near(*asScalar(continuous.samples.front().value), expected));
    ControllerSampleResult halfway = controller.sample(0.375, 0.125);
    CHECK(halfway.success() && near(*asScalar(halfway.samples.front().value), interpolation == Interpolation::Linear ? 1.25 : 0.15625));
    ControllerSampleResult returned = controller.sample(0.5, 0.125);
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
    const Transition easeOut{0, 1, 0.2, Interpolation::EaseOutCubic};
    CHECK(near(easeOut.sample(0.1), 0.875));
    CHECK(near(easeOut.sample(0.3), 1.0));
    CHECK(near(Easing(0, 0, 1, 1).sample(0.3), 0.3));
    CHECK(near(Easing(Interpolation::EaseInOut).sample(0.5), 0.5));
    CHECK(!Easing(-1, 0, 1, 0).valid());
    CHECK(near(Transition{}.sample(0), 1.0));
    _test_marker_intervals();
    _test_tween();
    _test_value_tracks();
    _test_blend_channels();
    testMixerExtension();
    testMotionNodeRegistry();
    testBlendPolicyExtension();
    testController();
    testControllerReverse(Interpolation::Linear);
    testControllerReverse(Interpolation::EaseInQuad);

    if (failures != 0) {
        std::cerr << failures << " test(s) failed\n";
        return 1;
    }
    std::cout << "OneMotion tests passed\n";
    return 0;
}
