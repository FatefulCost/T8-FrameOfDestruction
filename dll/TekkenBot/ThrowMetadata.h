#pragma once
#include "CancelFormat.h"
#include <cstdint>
#include <vector>

struct ThrowBreakRule {
    int buttons = 0; // Alternatives: bit 0 = 1, bit 1 = 2, bit 2 = 1+2.
    int start = 0, end = 0, transition = 0, target = 0;
    int counter = -1;
    bool held = false;
    bool tackle = false;
    int ground_selector = 0; // 1AF:N,840D:1; compares OTHER player's +1564.
};

// Only decode verified requirements. Reads and list walks are bounded, and an
// incomplete list is discarded rather than publishing a partial requirement.
template<class Read>
std::vector<ThrowBreakRule> ReadThrowRules(uintptr_t move, Read read) {
    using namespace cancel_format;
    std::vector<ThrowBreakRule> rules;
    uintptr_t cancels = 0;
    if (!move || !read(move + MoveListOffset, &cancels, sizeof(cancels)) || !cancels) return {};
    for (int i = 0; i < ListScanLimit; ++i) {
        const auto p = cancels + i * RecordBytes;
        uint64_t command = 0;
        uintptr_t requirements = 0;
        if (!read(p, &command, sizeof(command)) ||
            !read(p + offsetof(Cancel, requirements), &requirements, sizeof(requirements))) return {};
        if (command == EndCommand) return rules;
        if ((command != 0 && command != NeutralButton(BothPunches)) || !requirements) continue;
        ThrowBreakRule rule;
        bool supported = true, terminated = false, ground_marker = false;
        for (int j = 0; j < 64; ++j) {
            uint32_t pair[2]{};
            if (!read(requirements + j * RequirementBytes, pair, sizeof(pair))) return {};
            if (pair[0] == req::End) { terminated = true; break; }
            switch (pair[0]) {
            case req::GroundSelector:
                if (rule.ground_selector || pair[1] < 1 || pair[1] > 3) supported = false;
                rule.ground_selector = pair[1];
                break;
            case req::GroundMarker:
                if (ground_marker || pair[1] != 1) supported = false;
                ground_marker = true;
                break;
            case req::OnCounter: case req::OffCounter:
                if (pair[1] || rule.counter != -1) supported = false;
                rule.counter = pair[0] == req::OnCounter ? 1 : 0;
                break;
            case req::BreakOne: case req::BreakTwo: case req::BreakBoth:
                if (pair[1] || rule.buttons) supported = false;
                rule.buttons = 1 << (pair[0] - req::BreakOne);
                break;
            case req::SpecialBreak:
                if ((pair[1] != 5 && pair[1] != 3) || rule.buttons) supported = false;
                rule.buttons = pair[1] == 3 ? 4 : 1;
                rule.held = pair[1] == 5;
                rule.tackle = pair[1] == 3;
                break;
            default: supported = false; break;
            }
        }
        if (!terminated) return {};
        if (rule.ground_selector || ground_marker) {
            if (!rule.ground_selector || !ground_marker || rule.buttons || rule.counter != -1 || command != 0)
                supported = false;
            else rule.buttons = 1 << (rule.ground_selector - 1);
        }
        if (!supported || !rule.buttons) continue;
        if (command != 0 && !rule.tackle) continue;
        uint16_t target = 0;
        if (!read(p + offsetof(Cancel, start), &rule.start, sizeof(rule.start)) ||
            !read(p + offsetof(Cancel, end), &rule.end, sizeof(rule.end)) ||
            !read(p + offsetof(Cancel, transition), &rule.transition, sizeof(rule.transition)) ||
            !read(p + offsetof(Cancel, target), &target, sizeof(target))) return {};
        rule.target = target;
        if (rule.ground_selector && (rule.start != 1 || rule.end != 1 || rule.transition != 1)) continue;
        if (rule.start < 1 || (rule.start != 1 && !rule.tackle) || rule.end < rule.start || rule.end > 120 ||
            rule.transition < 1 || rule.transition > 600) continue;
        rules.push_back(rule);
    }
    return {};
}
