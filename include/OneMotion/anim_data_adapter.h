#pragma once

#include "OneMotion/animation.h"

#include <one_anim_data.h>

#include <functional>

namespace OneMotion {

struct AnimDataImportOptions {
    std::function<TargetId(std::string_view)> targetResolver;
    std::function<ChannelId(std::string_view)> channelResolver;
    std::function<ChannelAlgorithmId(std::string_view)> algorithmResolver;
};

AnimationCompileResult compileAnimData(const oneAnimData::AnimClip& source,
                                       AnimDataImportOptions options = {});

} // namespace OneMotion
