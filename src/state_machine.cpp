#include "OneMotion/state_machine.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <tuple>
#include <unordered_set>

namespace OneMotion {
namespace {

bool isError(const Diagnostic& diagnostic)
{
    return diagnostic.severity == DiagnosticSeverity::Error;
}

template <class T>
std::optional<int> compareOrdered(const ParameterValue& left, const ParameterValue& right)
{
    const auto* lhs = std::get_if<T>(&left);
    const auto* rhs = std::get_if<T>(&right);
    if (!lhs || !rhs) return std::nullopt;
    if (*lhs < *rhs) return -1;
    if (*rhs < *lhs) return 1;
    return 0;
}

std::optional<int> compareValues(const ParameterValue& left, const ParameterValue& right)
{
    if (left.index() != right.index()) return std::nullopt;
    if (const auto result = compareOrdered<bool>(left, right)) return result;
    if (const auto result = compareOrdered<std::int64_t>(left, right)) return result;
    if (const auto result = compareOrdered<double>(left, right)) return result;
    if (const auto result = compareOrdered<SymbolId>(left, right)) return result;
    if (std::holds_alternative<std::monostate>(left)) return 0;
    return std::nullopt;
}

bool compare(const ParameterValue& left, CompareOperation operation,
             const ParameterValue& right)
{
    const auto order = compareValues(left, right);
    if (!order) return operation == CompareOperation::NotEqual;
    switch (operation) {
    case CompareOperation::Equal: return *order == 0;
    case CompareOperation::NotEqual: return *order != 0;
    case CompareOperation::Less: return *order < 0;
    case CompareOperation::LessEqual: return *order <= 0;
    case CompareOperation::Greater: return *order > 0;
    case CompareOperation::GreaterEqual: return *order >= 0;
    }
    return false;
}

std::uint64_t sourceIdentity(const TransitionSource& source)
{
    if (source.kind == TransitionSource::Kind::State) return source.state.value();
    if (source.kind == TransitionSource::Kind::Alias) return source.alias.value();
    return 0;
}

} // namespace

Condition Condition::always()
{
    return {};
}

Condition Condition::compare(ParameterId parameter, CompareOperation operation,
                             ParameterValue operand)
{
    Condition result;
    result.kind = Kind::ParameterCompare;
    result.parameter = parameter;
    result.comparison = operation;
    result.operand = std::move(operand);
    return result;
}

Condition Condition::all(std::vector<Condition> children)
{
    Condition result;
    result.kind = Kind::All;
    result.children = std::move(children);
    return result;
}

Condition Condition::any(std::vector<Condition> children)
{
    Condition result;
    result.kind = Kind::Any;
    result.children = std::move(children);
    return result;
}

Condition Condition::negate(Condition child)
{
    Condition result;
    result.kind = Kind::Not;
    result.children.push_back(std::move(child));
    return result;
}

Condition Condition::custom(ConditionOpcodeId opcode, ByteBuffer config)
{
    Condition result;
    result.kind = Kind::Custom;
    result.customOpcode = opcode;
    result.customConfig = std::move(config);
    return result;
}

TransitionSource TransitionSource::fromState(StateId state)
{
    TransitionSource result;
    result.kind = Kind::State;
    result.state = state;
    return result;
}

TransitionSource TransitionSource::fromAlias(AliasId alias)
{
    TransitionSource result;
    result.kind = Kind::Alias;
    result.alias = alias;
    return result;
}

TransitionSource TransitionSource::anyState()
{
    TransitionSource result;
    result.kind = Kind::AnyState;
    return result;
}

bool StateMachineCompileResult::success() const
{
    return definition && std::none_of(diagnostics.begin(), diagnostics.end(), isError);
}

const StateDefinition* StateMachineDefinition::state(RegionId region, StateId stateId) const
{
    const auto foundRegion = std::find_if(_regions.begin(), _regions.end(),
        [region](const RegionDefinition& value) { return value.id == region; });
    if (foundRegion == _regions.end()) return nullptr;
    const auto foundState = std::find_if(foundRegion->states.begin(), foundRegion->states.end(),
        [stateId](const StateDefinition& value) { return value.id == stateId; });
    return foundState == foundRegion->states.end() ? nullptr : &*foundState;
}

const AliasDefinition* StateMachineDefinition::alias(AliasId aliasId) const
{
    const auto found = std::find_if(_aliases.begin(), _aliases.end(),
        [aliasId](const AliasDefinition& value) { return value.id == aliasId; });
    return found == _aliases.end() ? nullptr : &*found;
}

StateMachineCompileResult compileStateMachine(const StateMachineDocument& document,
                                              const ConditionRegistry& conditions)
{
    StateMachineCompileResult result;
    auto definition = std::make_shared<StateMachineDefinition>();
    definition->_regions = document.regions;
    definition->_aliases = document.aliases;
    definition->_transitions = document.transitions;
    definition->_initialEvaluation = document.initialEvaluation;
    definition->_maxTransitionsPerTick = document.maxTransitionsPerTick;

    const auto error = [&](std::string code, std::string message, std::uint64_t subject = 0) {
        result.diagnostics.push_back(
            {DiagnosticSeverity::Error, std::move(code), std::move(message), subject});
    };
    const auto warning = [&](std::string code, std::string message, std::uint64_t subject = 0) {
        result.diagnostics.push_back(
            {DiagnosticSeverity::Warning, std::move(code), std::move(message), subject});
    };

    if (definition->_regions.empty())
        error("state_machine.no_regions", "state machine has no regions");
    if (definition->_maxTransitionsPerTick == 0)
        error("state_machine.invalid_transition_limit", "maxTransitionsPerTick must be positive");

    std::unordered_set<RegionId, IdHash> regionIds;
    std::unordered_map<RegionId, std::unordered_set<StateId, IdHash>, IdHash> statesByRegion;
    for (const RegionDefinition& region : definition->_regions) {
        if (!region.id || !regionIds.insert(region.id).second)
            error("state_machine.duplicate_region", "region ID is empty or duplicated",
                  region.id.value());
        auto& stateIds = statesByRegion[region.id];
        for (const StateDefinition& state : region.states) {
            if (!state.id || !stateIds.insert(state.id).second)
                error("state_machine.duplicate_state", "state ID is empty or duplicated in region",
                      state.id.value());
        }
        if (!region.initial || !stateIds.contains(region.initial))
            error("state_machine.invalid_initial", "region initial state is missing",
                  region.id.value());
    }

    std::unordered_set<AliasId, IdHash> aliasIds;
    for (const AliasDefinition& alias : definition->_aliases) {
        if (!alias.id || !aliasIds.insert(alias.id).second)
            error("state_machine.duplicate_alias", "alias ID is empty or duplicated",
                  alias.id.value());
        const auto regionStates = statesByRegion.find(alias.region);
        if (regionStates == statesByRegion.end()) {
            error("state_machine.alias_region", "alias references an unknown region",
                  alias.id.value());
            continue;
        }
        if (!alias.global && alias.states.empty())
            error("state_machine.empty_alias", "non-global alias has no states", alias.id.value());
        for (StateId state : alias.states)
            if (!regionStates->second.contains(state))
                error("state_machine.alias_state", "alias references an unknown state",
                      alias.id.value());
    }

    const std::function<void(const Condition&, std::uint64_t)> validateCondition =
        [&](const Condition& condition, std::uint64_t subject) {
            if (condition.kind == Condition::Kind::ParameterCompare && !condition.parameter)
                error("state_machine.condition_parameter", "condition has an empty parameter ID",
                      subject);
            if (condition.kind == Condition::Kind::Not && condition.children.size() != 1)
                error("state_machine.condition_not", "Not condition requires exactly one child",
                      subject);
            if ((condition.kind == Condition::Kind::All || condition.kind == Condition::Kind::Any) &&
                condition.children.empty())
                error("state_machine.condition_children", "logical condition has no children",
                      subject);
            if (condition.kind == Condition::Kind::Custom &&
                (!condition.customOpcode || !conditions.contains(condition.customOpcode)))
                error("state_machine.condition_opcode", "custom condition opcode is not registered",
                      subject);
            for (const Condition& child : condition.children) validateCondition(child, subject);
        };

    std::set<std::tuple<std::uint64_t, std::uint64_t, std::uint64_t, int>> signatures;
    std::unordered_set<TransitionId, IdHash> transitionIds;
    for (const TransitionDefinition& transition : definition->_transitions) {
        if (!transition.id || !transitionIds.insert(transition.id).second)
            error("state_machine.duplicate_transition", "transition ID is empty or duplicated",
                  transition.id.value());
        const auto regionStates = statesByRegion.find(transition.region);
        if (regionStates == statesByRegion.end()) {
            error("state_machine.transition_region", "transition references an unknown region",
                  transition.id.value());
            continue;
        }
        if (!transition.target || !regionStates->second.contains(transition.target))
            error("state_machine.transition_target", "transition target is not in its region",
                  transition.id.value());
        if (transition.source.kind == TransitionSource::Kind::State &&
            !regionStates->second.contains(transition.source.state))
            error("state_machine.transition_source", "transition source is not in its region",
                  transition.id.value());
        if (transition.source.kind == TransitionSource::Kind::Alias) {
            const auto* alias = definition->alias(transition.source.alias);
            if (!alias || alias->region != transition.region)
                error("state_machine.transition_alias", "transition alias is missing or in another region",
                      transition.id.value());
        }
        if (!transition.allowSelfTransition &&
            transition.source.kind == TransitionSource::Kind::State &&
            transition.source.state == transition.target)
            error("state_machine.self_transition", "self transition requires explicit opt-in",
                  transition.id.value());

        validateCondition(transition.condition, transition.id.value());
        const auto signature = std::make_tuple(
            transition.region.value(), sourceIdentity(transition.source), transition.event.value(),
            transition.priority);
        if (!signatures.insert(signature).second)
            warning("state_machine.ambiguous_priority",
                    "transitions share region, source, event and priority; stable ID breaks the tie",
                    transition.id.value());
    }

    for (const RegionDefinition& region : definition->_regions) {
        std::unordered_set<StateId, IdHash> reachable{region.initial};
        bool changed = true;
        while (changed) {
            changed = false;
            for (const TransitionDefinition& transition : definition->_transitions) {
                if (transition.region != region.id) continue;
                bool sourceReachable = transition.source.kind == TransitionSource::Kind::AnyState;
                if (transition.source.kind == TransitionSource::Kind::State)
                    sourceReachable = reachable.contains(transition.source.state);
                if (transition.source.kind == TransitionSource::Kind::Alias) {
                    const auto* alias = definition->alias(transition.source.alias);
                    sourceReachable = alias && (alias->global || std::any_of(
                        alias->states.begin(), alias->states.end(),
                        [&](StateId state) { return reachable.contains(state); }));
                }
                if (sourceReachable && reachable.insert(transition.target).second) changed = true;
            }
        }
        for (const StateDefinition& state : region.states)
            if (!reachable.contains(state.id))
                warning("state_machine.unreachable_state", "state is unreachable from region entry",
                        state.id.value());
    }

    std::stable_sort(definition->_regions.begin(), definition->_regions.end(),
        [](const RegionDefinition& left, const RegionDefinition& right) {
            if (left.priority != right.priority) return left.priority > right.priority;
            return left.id < right.id;
        });
    std::stable_sort(definition->_transitions.begin(), definition->_transitions.end(),
        [](const TransitionDefinition& left, const TransitionDefinition& right) {
            if (left.region != right.region) return left.region < right.region;
            if (left.priority != right.priority) return left.priority > right.priority;
            return left.id < right.id;
        });

    if (std::none_of(result.diagnostics.begin(), result.diagnostics.end(), isError))
        result.definition = std::move(definition);
    return result;
}

StateMachineInstance::StateMachineInstance(
    std::shared_ptr<const StateMachineDefinition> definition,
    const ConditionRegistry& conditions)
    : _definition(std::move(definition)), _conditions(conditions)
{
    _conditions.freeze();
    if (!_definition) return;
    for (const RegionDefinition& region : _definition->regions())
        _activeStates.emplace(region.id, region.initial);
}

StateId StateMachineInstance::activeState(RegionId region) const
{
    const auto found = _activeStates.find(region);
    return found == _activeStates.end() ? StateId{} : found->second;
}

bool StateMachineInstance::evaluate(const Condition& condition,
                                    const ConditionContext& context,
                                    std::vector<Diagnostic>& diagnostics) const
{
    switch (condition.kind) {
    case Condition::Kind::Always:
        return true;
    case Condition::Kind::ParameterCompare: {
        const ParameterValue* value = context.parameters.find(condition.parameter);
        return value && compare(*value, condition.comparison, condition.operand);
    }
    case Condition::Kind::All:
        return std::all_of(condition.children.begin(), condition.children.end(),
            [&](const Condition& child) { return evaluate(child, context, diagnostics); });
    case Condition::Kind::Any:
        return std::any_of(condition.children.begin(), condition.children.end(),
            [&](const Condition& child) { return evaluate(child, context, diagnostics); });
    case Condition::Kind::Not:
        return condition.children.size() == 1 && !evaluate(condition.children.front(), context,
                                                            diagnostics);
    case Condition::Kind::Custom: {
        const ConditionOpcode* opcode = _conditions.find(condition.customOpcode);
        if (!opcode || !opcode->evaluate) {
            diagnostics.push_back({DiagnosticSeverity::Error,
                "state_machine.missing_condition_opcode",
                "compiled condition opcode is no longer registered",
                condition.customOpcode.value()});
            return false;
        }
        return opcode->evaluate(condition.customConfig, context);
    }
    }
    return false;
}

bool StateMachineInstance::matches(const TransitionSource& source, RegionId region,
                                   StateId active) const
{
    if (source.kind == TransitionSource::Kind::AnyState) return true;
    if (source.kind == TransitionSource::Kind::State) return source.state == active;
    const AliasDefinition* alias = _definition->alias(source.alias);
    if (!alias || alias->region != region) return false;
    if (alias->global)
        return std::find(alias->states.begin(), alias->states.end(), active) == alias->states.end();
    return std::find(alias->states.begin(), alias->states.end(), active) != alias->states.end();
}

bool StateMachineInstance::applyForEvent(
    const Event& event, const ParameterSnapshot& parameters,
    std::unordered_map<RegionId, StateId, IdHash>& states,
    StateMachineStepResult& result, std::size_t& transitionCount) const
{
    std::vector<const TransitionDefinition*> selected;
    for (const RegionDefinition& region : _definition->regions()) {
        const StateId active = states.at(region.id);
        for (const TransitionDefinition& transition : _definition->transitions()) {
            if (transition.region != region.id || transition.event != event.id ||
                !matches(transition.source, region.id, active) ||
                (!transition.allowSelfTransition && transition.target == active))
                continue;
            ConditionContext context{parameters, event};
            if (!evaluate(transition.condition, context, result.diagnostics)) continue;
            selected.push_back(&transition);
            break;
        }
    }
    if (selected.empty()) return false;

    if (transitionCount + selected.size() > _definition->maxTransitionsPerTick()) {
        result.diagnostics.push_back({DiagnosticSeverity::Error,
            "state_machine.transition_limit",
            "maxTransitionsPerTick exceeded; the whole update was rolled back", 0});
        return false;
    }

    for (const TransitionDefinition* transition : selected) {
        const StateId from = states.at(transition->region);
        const StateDefinition* fromState = _definition->state(transition->region, from);
        const StateDefinition* toState = _definition->state(transition->region, transition->target);
        const TransitionRecord record{transition->id, transition->region, from,
                                      transition->target, event.id,
                                      transition->transitionSpec};
        result.lifecycle.push_back({LifecyclePhase::StateLeft, record});
        if (fromState)
            result.actions.insert(result.actions.end(), fromState->onExit.begin(),
                                  fromState->onExit.end());
        result.lifecycle.push_back({LifecyclePhase::TransitionStarted, record});
        result.actions.insert(result.actions.end(), transition->actions.begin(),
                              transition->actions.end());
        states[transition->region] = transition->target;
        result.lifecycle.push_back({LifecyclePhase::StateEntered, record});
        if (toState)
            result.actions.insert(result.actions.end(), toState->onEnter.begin(),
                                  toState->onEnter.end());
        if (!transition->transitionSpec) {
            result.lifecycle.push_back({LifecyclePhase::TransitionCompleted, record});
            result.lifecycle.push_back({LifecyclePhase::StateFullyBlended, record});
        }
        result.transitions.push_back(record);
        ++transitionCount;
    }
    return true;
}

StateMachineStepResult StateMachineInstance::process(
    std::span<const Event> events, const ParameterSnapshot& parameters)
{
    StateMachineStepResult result;
    if (!_definition) {
        result.diagnostics.push_back({DiagnosticSeverity::Error,
            "state_machine.invalid_instance", "state machine instance is invalid", 0});
        return result;
    }

    auto candidateStates = _activeStates;
    std::size_t transitionCount = 0;
    const auto applyAutomatic = [&]() {
        bool changed = false;
        for (;;) {
            const std::size_t before = transitionCount;
            const bool applied = applyForEvent(Event{}, parameters, candidateStates, result,
                                               transitionCount);
            if (std::any_of(result.diagnostics.begin(), result.diagnostics.end(), isError))
                return false;
            if (!applied) break;
            changed = true;
            if (transitionCount == before) break;
        }
        return changed;
    };

    bool changed = false;
    if (!_firstEvaluation ||
        _definition->initialEvaluationPolicy() ==
            InitialEvaluationPolicy::EvaluateImmediately)
        changed = applyAutomatic() || changed;

    for (const Event& event : events) {
        if (!event.id) continue;
        changed = applyForEvent(event, parameters, candidateStates, result, transitionCount) || changed;
        if (std::any_of(result.diagnostics.begin(), result.diagnostics.end(), isError)) break;
        changed = applyAutomatic() || changed;
        if (std::any_of(result.diagnostics.begin(), result.diagnostics.end(), isError)) break;
    }

    _firstEvaluation = false;
    if (std::any_of(result.diagnostics.begin(), result.diagnostics.end(), isError)) {
        result.transitions.clear();
        result.lifecycle.clear();
        result.actions.clear();
        result.generation = _generation;
        return result;
    }

    _activeStates = std::move(candidateStates);
    if (changed) ++_generation;
    result.committed = true;
    result.changed = changed;
    result.generation = _generation;
    return result;
}

StateMachineSnapshot StateMachineInstance::snapshot() const
{
    StateMachineSnapshot result;
    result.generation = _generation;
    result.activeStates.reserve(_activeStates.size());
    for (const RegionDefinition& region : _definition->regions())
        result.activeStates.emplace_back(region.id, activeState(region.id));
    return result;
}

bool StateMachineInstance::restore(const StateMachineSnapshot& snapshot)
{
    if (!_definition || snapshot.activeStates.size() != _definition->regions().size()) return false;
    std::unordered_map<RegionId, StateId, IdHash> restored;
    for (const auto& [region, state] : snapshot.activeStates) {
        if (!_definition->state(region, state) || !restored.emplace(region, state).second) return false;
    }
    _activeStates = std::move(restored);
    _generation = snapshot.generation;
    _firstEvaluation = false;
    return true;
}

} // namespace OneMotion
