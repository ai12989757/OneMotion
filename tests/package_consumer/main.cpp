#include <OneMotion/state_machine.h>

int main()
{
    OneMotion::ConditionRegistry conditions;
    conditions.freeze();
    OneMotion::StateMachineDocument document;
    const auto region = OneMotion::makeId<OneMotion::RegionId>("consumer.region");
    const auto state = OneMotion::makeId<OneMotion::StateId>("consumer.state");
    document.regions.push_back({region, "consumer", state, 0, {{state, "ready"}}});
    return OneMotion::compileStateMachine(document, conditions).success() ? 0 : 1;
}
