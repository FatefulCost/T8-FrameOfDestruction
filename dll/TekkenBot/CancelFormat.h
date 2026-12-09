#pragma once
#include <cstddef>
#include <cstdint>

namespace cancel_format {
    // Byte offsets and strides in the x64 moveset. A requirement record
    // starts with its ID and parameter, followed by three more DWORDs.
    inline constexpr uintptr_t MoveListOffset = 0x98;
    inline constexpr size_t RecordBytes = 0x28;
    struct Cancel {
        uint64_t command;
        uintptr_t requirements, extra;
        int start, end, transition;
        uint16_t target, flags;
    };
    static_assert(sizeof(Cancel) == RecordBytes);
    inline constexpr size_t RequirementBytes = 0x14;
    inline constexpr size_t NextId = RequirementBytes / sizeof(uint32_t);
    inline constexpr size_t NextParameter = NextId + 1;
    inline constexpr int ListScanLimit = 128; // Stop even if a damaged list has no terminator.
    inline constexpr int OpenEnd = 32767; // An open-ended cancel window in the moveset.

    // Commands and target aliases are separate fields, even where their values coincide.
    inline constexpr uint64_t EndCommand = 0x8000;
    inline constexpr uint64_t GroupCommand = 0x8012;
    inline constexpr uint16_t FirstAlias = 0x8000;
    inline constexpr uint16_t IdleAlias = 0x8001;
    inline constexpr uint16_t FaceUpLandingAlias = 0x8004;
    inline constexpr uint16_t GroundEntryAlias = 0x8006;
    inline constexpr uint16_t FaceDownLandingAlias = 0x8008;
    constexpr bool has_landing_tick(int destination) {
        return destination == FaceUpLandingAlias || destination == FaceDownLandingAlias;
    }
    inline constexpr uint16_t GroundAlias = 0x8009;
    inline constexpr uint16_t FaceDownExitAlias = 0x800a;
    inline constexpr uint16_t GroundRollAlias = 0x800b, GroundRestAlias = 0x800c;

    // The high nibble identifies a button command; bits 32..35 select attack buttons.
    inline constexpr int CommandKindShift = 60;
    inline constexpr uint64_t ButtonKind = 4;
    inline constexpr int ButtonMaskShift = 32;
    inline constexpr int LeftPunch = 1, RightPunch = 2, LeftKick = 4, RightKick = 8;
    inline constexpr int BothPunches = LeftPunch | RightPunch;
    inline constexpr int AllButtons = BothPunches | LeftKick | RightKick;
    constexpr uint64_t NeutralButton(int mask) {
        return (ButtonKind << CommandKindShift) | (uint64_t(mask) << ButtonMaskShift);
    }

    // Complete flag values observed on supported cancel records, not independent bit tests.
    namespace flags {
        inline constexpr uint16_t DirectionalExit = 0xd0; // Movement option following a buffered attack window.
        inline constexpr uint16_t Automatic = 0x41, ConditionalAutomatic = 0xc1;
        inline constexpr uint16_t Direct = 0x50, AlternateButton = 0x250;
        inline constexpr uint16_t StateMarker = 0x101, AlternateMarker = 0x241;
        inline constexpr uint16_t ButtonLatch = 0x110, AliasExit = 0x150;
        inline constexpr uint16_t AutomaticAlias = 0x141;
    }

    // Requirement IDs name their use in verified layouts, not a full VM opcode specification.
    namespace req {
        inline constexpr uint32_t End = 0x44c;
        inline constexpr uint32_t WallDirection = 184, BufferedButton = 358;
        inline constexpr uint32_t ContactA = 43, HitRoute = 44, ContactB = 45, ContactC = 47;
        inline constexpr uint32_t GainRoute = 51, PairedRedirect = 66, CinematicRoute = 0x82ad;
        inline constexpr uint32_t ForkCondition = 0x83d0;
        inline constexpr uint32_t PoseTimer = 0x8238, StanceBuffer = 0x1dc;
        inline constexpr uint32_t LatchedInput = 0x8152, DirectionLatch = 0x81fc;
        // Throw predicates tested by the break-window reader.
        inline constexpr uint32_t GroundSelector = 0x1af, GroundMarker = 0x840d;
        inline constexpr uint32_t OnCounter = 0x1cc, OffCounter = 0x1cd;
        inline constexpr uint32_t BreakOne = 0x83, BreakTwo = 0x84, BreakBoth = 0x85;
        inline constexpr uint32_t SpecialBreak = 0x87;
    }
}
