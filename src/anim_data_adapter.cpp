#include "OneMotion/anim_data_adapter.h"

#include <algorithm>
#include <cmath>

namespace OneMotion {
namespace {

bool isStep(oneAnimData::TangentType type)
{
    return type == oneAnimData::TangentType::Step ||
           type == oneAnimData::TangentType::StepNext;
}

bool isDirectlySupported(oneAnimData::TangentType type)
{
    return type == oneAnimData::TangentType::Linear || isStep(type);
}

} // namespace

AnimationCompileResult compileAnimData(const oneAnimData::AnimClip& source,
                                       AnimDataImportOptions options)
{
    AnimationCompileResult result;
    if (!std::isfinite(source.framesPerSecond) || source.framesPerSecond <= 0.0) {
        result.diagnostics.push_back({DiagnosticSeverity::Error, "animdata.invalid_fps",
                                      "OneAnimData framesPerSecond must be positive", 0});
        return result;
    }
    if (!std::isfinite(source.startTime) || !std::isfinite(source.endTime) ||
        source.endTime < source.startTime) {
        result.diagnostics.push_back({DiagnosticSeverity::Error, "animdata.invalid_range",
                                      "OneAnimData time range is invalid", 0});
        return result;
    }

    const auto targetResolver = options.targetResolver
        ? std::move(options.targetResolver)
        : [](std::string_view name) { return makeId<TargetId>(name); };
    const auto channelResolver = options.channelResolver
        ? std::move(options.channelResolver)
        : [](std::string_view name) { return makeId<ChannelId>(name); };
    const auto algorithmResolver = options.algorithmResolver
        ? std::move(options.algorithmResolver)
        : [](std::string_view) { return Builtin::Replace; };

    Clip clip;
    clip.durationSeconds = (source.endTime - source.startTime) / source.framesPerSecond;
    std::uint64_t order = 0;
    for (const oneAnimData::AnimNode& node : source.nodes) {
        const TargetId target = targetResolver(node.nodeName);
        for (const oneAnimData::AnimCurve& curve : node.curves) {
            ScalarTrack track;
            track.target = target;
            track.channel = channelResolver(curve.attrName);
            track.algorithm = algorithmResolver(curve.attrName);
            track.order = order++;

            if (curve.keys.empty() && curve.hasStaticValue) {
                track.keys.push_back({0.0, curve.staticValue, Interpolation::Step});
            } else {
                bool warned = false;
                for (const oneAnimData::AnimKey& key : curve.keys) {
                    track.keys.push_back({
                        (key.time - source.startTime) / source.framesPerSecond,
                        key.value,
                        isStep(key.outTangentType) ? Interpolation::Step : Interpolation::Linear});
                    if (!warned && !isDirectlySupported(key.outTangentType)) {
                        result.diagnostics.push_back({DiagnosticSeverity::Warning,
                            "animdata.tangent_downgrade",
                            "non-linear OneAnimData tangent was downgraded to linear; bake or add a curve adapter",
                            track.channel.value()});
                        warned = true;
                    }
                }
            }
            clip.tracks.push_back(std::move(track));
        }
    }

    AnimationCompileResult compiled = compileClip(std::move(clip));
    compiled.diagnostics.insert(compiled.diagnostics.begin(), result.diagnostics.begin(),
                                result.diagnostics.end());
    return compiled;
}

} // namespace OneMotion
