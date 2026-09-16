#pragma once

#include "OneMotion/core.h"

#include <functional>
#include <memory>

namespace OneMotion {

struct Event {
    EventId id;
    ParameterValue payload;
};

enum class CompareOperation : std::uint8_t {
    Equal,
    NotEqual,
    Less,
    LessEqual,
    Greater,
    GreaterEqual
};

struct Condition {
    enum class Kind : std::uint8_t { Always, ParameterCompare, All, Any, Not, Custom };

    Kind kind = Kind::Always;
    ParameterId parameter;
    CompareOperation comparison = CompareOperation::Equal;
    ParameterValue operand;
    std::vector<Condition> children;
    ConditionOpcodeId customOpcode;
    ByteBuffer customConfig;

    static Condition always();
    static Condition compare(ParameterId parameter, CompareOperation operation,
                             ParameterValue operand);
    static Condition all(std::vector<Condition> children);
    static Condition any(std::vector<Condition> children);
    static Condition negate(Condition child);
    static Condition custom(ConditionOpcodeId opcode, ByteBuffer config = {});
};

struct ConditionContext {
    const ParameterSnapshot& parameters;
    const Event& event;
};

struct ConditionOpcode {
    Version version;
    bool deterministic = true;
    bool threadSafe = true;
    std::function<bool(std::span<const std::byte>, const ConditionContext&)> evaluate;
};

using ConditionRegistry = Registry<ConditionOpcodeId, ConditionOpcode>;

struct Action {
    ActionTypeId type;
    Value payload;
};

enum class StateReentryPolicy : std::uint8_t { Resume, Restart, Reset };
enum class InitialEvaluationPolicy : std::uint8_t { SkipAutomaticTransitions, EvaluateImmediately };

struct StateDefinition {
    StateId id;
    std::string name;
    StatePayloadId payload;
    StateReentryPolicy reentry = StateReentryPolicy::Restart;
    std::vector<Action> onEnter;
    std::vector<Action> onExit;
};

struct RegionDefinition {
    RegionId id;
    std::string name;
    StateId initial;
    int priority = 0;
    std::vector<StateDefinition> states;
};

struct AliasDefinition {
    AliasId id;
    RegionId region;
    std::vector<StateId> states;
    bool global = false;
};

struct TransitionSource {
    enum class Kind : std::uint8_t { State, Alias, AnyState };

    Kind kind = Kind::State;
    StateId state;
    AliasId alias;

    static TransitionSource fromState(StateId state);
    static TransitionSource fromAlias(AliasId alias);
    static TransitionSource anyState();
};

struct TransitionDefinition {
    TransitionId id;
    RegionId region;
    TransitionSource source;
    EventId event;
    Condition condition;
    StateId target;
    int priority = 0;
    TransitionSpecId transitionSpec;
    bool allowSelfTransition = false;
    std::vector<Action> actions;
};

struct StateMachineDocument {
    std::vector<RegionDefinition> regions;
    std::vector<AliasDefinition> aliases;
    std::vector<TransitionDefinition> transitions;
    InitialEvaluationPolicy initialEvaluation =
        InitialEvaluationPolicy::SkipAutomaticTransitions;
    std::size_t maxTransitionsPerTick = 64;
};

class StateMachineDefinition;

struct StateMachineCompileResult {
    std::shared_ptr<const StateMachineDefinition> definition;
    std::vector<Diagnostic> diagnostics;

    bool success() const;
};

StateMachineCompileResult compileStateMachine(const StateMachineDocument& document,
                                              const ConditionRegistry& conditions);

class StateMachineDefinition {
public:
    const std::vector<RegionDefinition>& regions() const { return _regions; }
    const std::vector<TransitionDefinition>& transitions() const { return _transitions; }
    const StateDefinition* state(RegionId region, StateId state) const;
    const AliasDefinition* alias(AliasId alias) const;
    InitialEvaluationPolicy initialEvaluationPolicy() const { return _initialEvaluation; }
    std::size_t maxTransitionsPerTick() const { return _maxTransitionsPerTick; }

private:
    friend StateMachineCompileResult compileStateMachine(const StateMachineDocument&,
                                                         const ConditionRegistry&);

    std::vector<RegionDefinition> _regions;
    std::vector<AliasDefinition> _aliases;
    std::vector<TransitionDefinition> _transitions;
    InitialEvaluationPolicy _initialEvaluation =
        InitialEvaluationPolicy::SkipAutomaticTransitions;
    std::size_t _maxTransitionsPerTick = 64;
};

enum class LifecyclePhase : std::uint8_t {
    StateLeft,
    TransitionStarted,
    StateEntered,
    TransitionCompleted,
    TransitionInterrupted,
    StateFullyBlended
};

struct TransitionRecord {
    TransitionId transition;
    RegionId region;
    StateId from;
    StateId to;
    EventId event;
    TransitionSpecId transitionSpec;
};

struct LifecycleRecord {
    LifecyclePhase phase = LifecyclePhase::TransitionStarted;
    TransitionRecord transition;
};

struct StateMachineSnapshot {
    std::uint64_t generation = 0;
    std::vector<std::pair<RegionId, StateId>> activeStates;
};

struct StateMachineStepResult {
    bool committed = false;
    bool changed = false;
    std::uint64_t generation = 0;
    std::vector<TransitionRecord> transitions;
    std::vector<LifecycleRecord> lifecycle;
    std::vector<Action> actions;
    std::vector<Diagnostic> diagnostics;
};

class StateMachineInstance {
public:
    StateMachineInstance(std::shared_ptr<const StateMachineDefinition> definition,
                         const ConditionRegistry& conditions);

    bool valid() const { return static_cast<bool>(_definition); }
    StateId activeState(RegionId region) const;
    std::uint64_t generation() const { return _generation; }

    StateMachineStepResult process(std::span<const Event> events,
                                   const ParameterSnapshot& parameters);
    StateMachineSnapshot snapshot() const;
    bool restore(const StateMachineSnapshot& snapshot);

private:
    bool evaluate(const Condition& condition, const ConditionContext& context,
                  std::vector<Diagnostic>& diagnostics) const;
    bool matches(const TransitionSource& source, RegionId region, StateId active) const;
    bool applyForEvent(const Event& event, const ParameterSnapshot& parameters,
                       std::unordered_map<RegionId, StateId, IdHash>& states,
                       StateMachineStepResult& result, std::size_t& transitionCount) const;

    std::shared_ptr<const StateMachineDefinition> _definition;
    ConditionRegistry _conditions;
    std::unordered_map<RegionId, StateId, IdHash> _activeStates;
    std::uint64_t _generation = 0;
    bool _firstEvaluation = true;
};

} // namespace OneMotion
