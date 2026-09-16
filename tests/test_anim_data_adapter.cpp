#include "OneMotion/anim_data_adapter.h"

#include <cmath>
#include <iostream>

int main()
{
    oneAnimData::AnimClip source;
    source.framesPerSecond = 24.0;
    source.startTime = 0.0;
    source.endTime = 24.0;
    oneAnimData::AnimCurve opacity;
    opacity.attrName = "opacity";
    opacity.keys.push_back({0.0, 0.0, oneAnimData::TangentType::Linear,
                            oneAnimData::TangentType::Linear});
    opacity.keys.push_back({24.0, 1.0, oneAnimData::TangentType::Linear,
                            oneAnimData::TangentType::Linear});
    source.nodes.push_back({"panel", {std::move(opacity)}});

    OneMotion::AnimationCompileResult compiled = OneMotion::compileAnimData(source);
    if (!compiled.success()) {
        std::cerr << "OneAnimData adapter compilation failed\n";
        return 1;
    }
    OneMotion::MotionSampleResult sample = compiled.node->sample({0.5, 0.0});
    if (sample.samples.size() != 1) return 1;
    const auto value = OneMotion::asScalar(sample.samples.front().value);
    if (!value || std::abs(*value - 0.5) > 1e-9) return 1;
    std::cout << "OneAnimData adapter tests passed\n";
    return 0;
}
