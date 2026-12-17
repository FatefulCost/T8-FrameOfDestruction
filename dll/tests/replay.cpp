// Headless replay of the production reader, snapshots and GameLog.
// Rendering/logging endpoints are stubs; no process attachment or DLL loading.
#include "stdafx.h"
#include "TekkenBot/GameLog.h"
#include <fstream>
#include <cassert>

static int current_frame;
static bool trace_flights;
namespace console {
    std::shared_ptr<PlayerSnapshot> p1, p2;
    void AddLog(const std::string&) {}
    void AddLogError(const std::string& text) { throw std::runtime_error(text); }
}
namespace overlay {
    void UpdateThrowTimeline(int, const ThrowTimeline&) {}
    void ClearThrowTimelines() {}
    static uint64_t next_id = 0;
    static std::map<uint64_t, std::string> texts;
    uint64_t AddFlyingText(const std::string& text, const std::optional<ScreenAnchor>&, const std::string&,
        const std::optional<WorldPoint>&) {
        texts[++next_id] = text;
        if (trace_flights && !text.empty()) std::cout << current_frame << '\t' << text << '\n';
        return next_id;
    }
    uint64_t AddPublishedFlyingText(const std::string& text, const std::optional<ScreenAnchor>&,
        const std::optional<WorldPoint>&) { return AddFlyingText(text); }
    uint64_t UpdateFlyingText(uint64_t id, const std::string& text, const std::optional<ScreenAnchor>&,
        const std::optional<WorldPoint>&) {
        assert(texts.count(id) == 1);
        texts[id] = text;
        if (trace_flights && !text.empty()) std::cout << current_frame << '\t' << text << '\n';
        return id;
    }
}

static void test_session_frames(const std::shared_ptr<PlayerSnapshot>& template_player) {
    auto player = std::make_shared<PlayerSnapshot>(*template_player);
    player->char_id = static_cast<MoveInfoEnums::CharacterCodes>(17);
    player->move_id = 1717;
    player->recovery = 49;
    player->actionable_frame = -1;
    GameLog writer;
    writer.track_action_frame(true, player);
    player->move_id = 1719;
    player->recovery = 55;
    player->actionable_frame = 26;
    writer.track_action_frame(true, player);
    GameLog reader;
    assert(!reader.get_action_frame(player));
    assert(writer.get_action_frame(player) == 26);
    player->actionable_frame = 25;
    writer.track_action_frame(true, player);
    assert(writer.get_action_frame(player) == 25);
}

int main(int argc, char** argv) {
    assert(MoveInfoEnums::SafeEnum<MoveInfoEnums::AttackType>::to_string(
        static_cast<MoveInfoEnums::AttackType>(6291460)) == "S.LOW");
    assert(MoveInfoEnums::SafeEnum<MoveInfoEnums::AttackType>::to_string(
        static_cast<MoveInfoEnums::AttackType>(1048579)) == "S.MID");
    if (argc < 2) return 2;
    bool swap = false;
    for (int i = 2; i < argc; ++i) {
        if (std::string_view(argv[i]) == "swap") swap = true;
        else if (std::string_view(argv[i]) == "--flights") trace_flights = true;
        else return 2;
    }
    // Recorded 3.03.02 rollback slots: two consecutive Alisa audit captures.
    std::vector<uint8_t> slot{0xbc,0xcb,0xd8,0xfb,0,0,0,0,0xc9,0x65,0xec,0x3d,0x44,0x83,0x90,0x34};
    assert(GameReader::decode_fa_slot(slot, 0) == 33);
    slot[0] = 0xb2; slot[1] = 0x65; slot[2] = 0x1b; slot[3] = 0xcd;
    assert(GameReader::decode_fa_slot(slot, 0) == -17);
    slot[3] ^= 0x10;
    assert(!GameReader::decode_fa_slot(slot, 0));
    assert(!GameReader::decode_fa_slot(slot, 1));
    slot[0] = 0xd5; slot[1] = 0xca; slot[2] = 0x65; slot[3] = 0x1c;
    assert(GameReader::decode_fa_slot(slot, 0) == PlayerSnapshot::BlankFA);
    assert(GameReader::get_4_bytes_from_data_block({ 0xf7, 0xff, 0xff, 0xff }, 0) == -9);
    assert(GameReader::get_4_bytes_from_data_block({ 0xff, 0xff, 0xff, 0xff }, 0) == -1);
    std::ifstream input(argv[1]);
    size_t count;
    if (!(input >> count) || count > 100) return 2;
    std::vector<std::string> names(count);
    for (auto& name : names) input >> name;
    GameLog log([](const std::string& value) {
        if (!trace_flights && !value.empty()) std::cout << current_frame << '\t' << value << '\n';
    });
    bool tested_session = false;
    while (input >> current_frame) {
        std::shared_ptr<PlayerSnapshot> players[2];
        for (auto& player : players) {
            std::map<std::string, int> fields;
            for (const auto& name : names) {
                uint32_t value;
                if (!(input >> value)) return 3;
                std::vector<uint8_t> bytes(4);
                for (int i = 0; i < 4; ++i) bytes[i] = static_cast<uint8_t>(value >> (8 * i));
                fields[name] = GameReader::get_4_bytes_from_data_block(bytes, 0);
            }
            player = std::make_shared<PlayerSnapshot>(fields);
            if (fields.contains("native_fa")) player->native_fa = fields.at("native_fa");
            if (fields.contains("neutral_attack_frame"))
                player->neutral_attack_frame = fields.at("neutral_attack_frame");
        }
        if (!tested_session) {
            test_session_frames(players[0]);
            tested_session = true;
        }
        if (swap) std::swap(players[0], players[1]);
        try {
            log.track_gamedata(std::make_shared<GameSnapshot>(players[0], players[1], current_frame, false));
        }
        catch (const std::exception& error) {
            std::cerr << "frame " << current_frame << ": " << error.what() << '\n';
            return 4;
        }
    }
    return 0;
}
