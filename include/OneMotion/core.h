#pragma once

#include <cstddef>
#include <compare>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace OneMotion {

constexpr std::uint64_t stableHash(std::string_view text)
{
    std::uint64_t value = 14695981039346656037ull;
    for (const char character : text) {
        value ^= static_cast<std::uint8_t>(character);
        value *= 1099511628211ull;
    }
    return value;
}

template <class Tag>
class Id {
public:
    constexpr Id() = default;
    explicit constexpr Id(std::uint64_t value) : _value(value) {}

    constexpr std::uint64_t value() const { return _value; }
    explicit constexpr operator bool() const { return _value != 0; }

    friend constexpr bool operator==(Id, Id) = default;
    friend constexpr auto operator<=>(Id, Id) = default;

private:
    std::uint64_t _value = 0;
};

template <class IdType>
constexpr IdType makeId(std::string_view text)
{
    return text.empty() ? IdType{} : IdType{stableHash(text)};
}

struct StateTag;
struct RegionTag;
struct EventTag;
struct ParameterTag;
struct SymbolTag;
struct TransitionTag;
struct TransitionSpecTag;
struct StatePayloadTag;
struct ActionTypeTag;
struct AliasTag;
struct TargetTag;
struct ChannelTag;
struct ValueTypeTag;
struct BlendPolicyTag;
struct ChannelAlgorithmTag;
struct InterruptPolicyTag;
struct MotionNodeTypeTag;
struct ConditionOpcodeTag;
struct ProfileTag;
struct LayerTag;

using StateId = Id<StateTag>;
using RegionId = Id<RegionTag>;
using EventId = Id<EventTag>;
using ParameterId = Id<ParameterTag>;
using SymbolId = Id<SymbolTag>;
using TransitionId = Id<TransitionTag>;
using TransitionSpecId = Id<TransitionSpecTag>;
using StatePayloadId = Id<StatePayloadTag>;
using ActionTypeId = Id<ActionTypeTag>;
using AliasId = Id<AliasTag>;
using TargetId = Id<TargetTag>;
using ChannelId = Id<ChannelTag>;
using ValueTypeId = Id<ValueTypeTag>;
using BlendPolicyId = Id<BlendPolicyTag>;
using ChannelAlgorithmId = Id<ChannelAlgorithmTag>;
using InterruptPolicyId = Id<InterruptPolicyTag>;
using MotionNodeTypeId = Id<MotionNodeTypeTag>;
using ConditionOpcodeId = Id<ConditionOpcodeTag>;
using ProfileId = Id<ProfileTag>;
using LayerId = Id<LayerTag>;

struct IdHash {
    template <class Tag>
    std::size_t operator()(Id<Tag> id) const noexcept
    {
        return static_cast<std::size_t>(id.value() ^ (id.value() >> 32u));
    }
};

struct Version {
    std::uint16_t major = 1;
    std::uint16_t minor = 0;
    std::uint16_t patch = 0;

    friend bool operator==(const Version&, const Version&) = default;
};

enum class DiagnosticSeverity : std::uint8_t { Info, Warning, Error };

struct Diagnostic {
    DiagnosticSeverity severity = DiagnosticSeverity::Error;
    std::string code;
    std::string message;
    std::uint64_t subject = 0;
};

using ParameterValue = std::variant<std::monostate, bool, std::int64_t, double, SymbolId>;

class ParameterSnapshot {
public:
    void set(ParameterId id, ParameterValue value);
    const ParameterValue* find(ParameterId id) const;
    bool contains(ParameterId id) const;
    std::size_t size() const { return _values.size(); }

private:
    std::unordered_map<ParameterId, ParameterValue, IdHash> _values;
};

using ByteBuffer = std::vector<std::byte>;

class Value {
public:
    Value() = default;
    Value(ValueTypeId type, ByteBuffer bytes) : _type(type), _bytes(std::move(bytes)) {}

    ValueTypeId type() const { return _type; }
    std::span<const std::byte> bytes() const { return _bytes; }
    bool empty() const { return !_type || _bytes.empty(); }

    template <class T>
    static Value fromPod(ValueTypeId type, const T& value)
    {
        static_assert(std::is_trivially_copyable_v<T>);
        ByteBuffer bytes(sizeof(T));
        std::memcpy(bytes.data(), &value, sizeof(T));
        return Value(type, std::move(bytes));
    }

    template <class T>
    std::optional<T> readPod(ValueTypeId expectedType) const
    {
        static_assert(std::is_trivially_copyable_v<T>);
        if (_type != expectedType || _bytes.size() != sizeof(T)) return std::nullopt;
        T result{};
        std::memcpy(&result, _bytes.data(), sizeof(T));
        return result;
    }

    friend bool operator==(const Value&, const Value&) = default;

private:
    ValueTypeId _type;
    ByteBuffer _bytes;
};

namespace Builtin {
inline constexpr ValueTypeId ScalarValue = makeId<ValueTypeId>("builtin.value.scalar.f64");
inline constexpr BlendPolicyId StepBlend = makeId<BlendPolicyId>("builtin.blend.step");
inline constexpr BlendPolicyId CrossFadeBlend = makeId<BlendPolicyId>("builtin.blend.crossfade");
inline constexpr ChannelAlgorithmId Replace =
    makeId<ChannelAlgorithmId>("builtin.channel.replace");
inline constexpr ChannelAlgorithmId Add = makeId<ChannelAlgorithmId>("builtin.channel.add");
inline constexpr ChannelAlgorithmId Multiply =
    makeId<ChannelAlgorithmId>("builtin.channel.multiply");
inline constexpr ChannelAlgorithmId WeightedMix =
    makeId<ChannelAlgorithmId>("builtin.channel.weighted-mix");
inline constexpr InterruptPolicyId InterruptReplace =
    makeId<InterruptPolicyId>("builtin.interrupt.replace");
inline constexpr InterruptPolicyId InterruptContinue =
    makeId<InterruptPolicyId>("builtin.interrupt.continue-current");
inline constexpr InterruptPolicyId InterruptReverse =
    makeId<InterruptPolicyId>("builtin.interrupt.reverse");
inline constexpr InterruptPolicyId InterruptQueue =
    makeId<InterruptPolicyId>("builtin.interrupt.queue");
}

inline Value scalarValue(double value)
{
    return Value::fromPod(Builtin::ScalarValue, value);
}

inline std::optional<double> asScalar(const Value& value)
{
    return value.readPod<double>(Builtin::ScalarValue);
}

template <class IdType, class Entry>
class Registry {
public:
    bool add(IdType id, Entry entry)
    {
        if (_frozen || !id) return false;
        return _entries.emplace(id, std::move(entry)).second;
    }

    const Entry* find(IdType id) const
    {
        const auto found = _entries.find(id);
        return found == _entries.end() ? nullptr : &found->second;
    }

    bool contains(IdType id) const { return find(id) != nullptr; }
    void freeze() { _frozen = true; }
    bool frozen() const { return _frozen; }
    std::size_t size() const { return _entries.size(); }

private:
    bool _frozen = false;
    std::unordered_map<IdType, Entry, IdHash> _entries;
};

} // namespace OneMotion
