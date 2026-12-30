#include "OneMotion/step_player.h"
#include <iostream>
#include <string>

int main()
{
    OneMotion::StepPlayer<int, 3> player;
    auto check = [&](std::uint64_t now, int expected, std::uint64_t wake) {
        if (player.sample(now) != expected || player.nextWakeMs() != wake || player.running() != bool(wake))
            throw std::logic_error("Unexpected step at " + std::to_string(now));
    };
    check(0, 0, 0);
    player.play({1, 3, 5}, 7, 0);
    check(6, 1, 7);
    check(7, 3, 14);
    check(8, 3, 14);
    check(20, 5, 21);
    check(21, 1, 28);
    check(21000000010ULL, 3, 21000000014ULL);
    check(21000000001ULL, 3, 21000000014ULL);
    player.play({3, 1, 2}, 5, 21000000011ULL);
    check(21000000011ULL, 3, 21000000016ULL);
    try {
        player.play({7, 8, 9}, 0, 21000000011ULL);
        return 1;
    } catch (const std::invalid_argument&) {}
    check(21000000016ULL, 1, 21000000021ULL);
    player.reset(8);
    check(21000000022ULL, 8, 0);
    constexpr auto LAST = (std::numeric_limits<std::uint64_t>::max)();
    player.play({4, 3, 2}, 2, LAST - 4);
    check(LAST - 2, 3, LAST);
    check(LAST, 2, 0);
    std::cout << "PASS stepped playback, skips, replacement, cancellation and clock limit\n";
}
