#include "OneMotion/core.h"

namespace OneMotion {

void ParameterSnapshot::set(ParameterId id, ParameterValue value)
{
    if (id) _values[id] = std::move(value);
}

const ParameterValue* ParameterSnapshot::find(ParameterId id) const
{
    const auto found = _values.find(id);
    return found == _values.end() ? nullptr : &found->second;
}

bool ParameterSnapshot::contains(ParameterId id) const
{
    return _values.contains(id);
}

} // namespace OneMotion
