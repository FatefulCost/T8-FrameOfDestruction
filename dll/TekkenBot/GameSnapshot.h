#pragma once
#include <vector>
#include <map>
#include <string>
#include <memory>
#include <cstdint>
#include <stdexcept>
#include <algorithm>
#include <Windows.h>
#include <iostream>
#include "MoveInfoEnums.h"
#include "ConfigParser.h"
#include "SpatialPosition.h"
#include "ThrowMetadata.h"
#include "StanceMetadata.h"

#undef max
#undef min

struct Entry {
    int char_id;
    std::string char_name;
    bool is_player;
    std::string move_id;
    std::string fa;
    std::string hit_type;
    std::string complex_state;
    std::optional<WorldPoint> flying_origin;
    bool contact = false;
    bool forced_continuation = false;
};

class PlayerSnapshot {
public:
    int move_id;
    MoveInfoEnums::SimpleMoveStates simple_state;
    MoveInfoEnums::AttackType attack_type;
    int startup;
    MoveInfoEnums::ComplexMoveStates complex_state;
    int damage_taken;
    int move_timer;
    int raw_move_timer;
    int recovery;
    int actionable_frame;
    int neutral_attack_frame = 0;
    ForcedContinuation forced;
    AutoHandoff handoff;
    AttackRoutes attack_routes;
    AutoHandoff contact_handoff;
    WallReaction wall_reaction;
    bool ground_endpoint = false;
    RecoveryExit recovery_exit;
    int knockdown_check_end = 0;
    int attack_exit_frame = 0; // First actionable tick; zero if the moveset layout is unknown.
    int published_frame_advantage;
    static constexpr int BlankFA = 1000;
    std::optional<int> native_fa; // BlankFA is a valid publication; nullopt means unreadable.
    int frames_til_next_move;
    MoveInfoEnums::CharacterCodes char_id;
    MoveInfoEnums::ThrowTechs throw_tech;
    MoveInfoEnums::InputDirectionCodes input_direction;
    MoveInfoEnums::InputAttackCodes input_button;
    MoveInfoEnums::StunStates stun_state;
    MoveInfoEnums::HitOutcome hit_outcome;
    std::optional<WorldPoint> contact_position;
    std::optional<WorldPoint> body_position;
    std::optional<WorldPoint> attack_hitbox_position;
    bool throw_fields_valid = false;
    bool ground_buffer_valid = false;
    int ground_buffer = 0;
    uint32_t raw_throw_tag = 0;
    uint32_t raw_throw_input = 0;
    bool throw_accepted = false;
    bool throw_counter = false;
    float throw_animation = 0;
    std::vector<ThrowBreakRule> throw_rules;

    PlayerSnapshot(const std::map<std::string, int>& player_data_dict) {
        move_id = player_data_dict.at("move_id");
        simple_state = static_cast<MoveInfoEnums::SimpleMoveStates>(player_data_dict.at("simple_move_state"));
        attack_type = static_cast<MoveInfoEnums::AttackType>(player_data_dict.at("attack_type"));
        startup = player_data_dict.at("attack_startup");
        complex_state = static_cast<MoveInfoEnums::ComplexMoveStates>(player_data_dict.at("complex_move_state"));
        damage_taken = player_data_dict.at("damage_taken");
        raw_move_timer = player_data_dict.at("move_timer");
        move_timer = (startup == 0) ? 0 : raw_move_timer;
        recovery = player_data_dict.at("recovery");
        auto action = player_data_dict.find("actionable_frame");
        actionable_frame = action == player_data_dict.end() ? -1 : action->second;
        auto advantage = player_data_dict.find("published_frame_advantage");
        published_frame_advantage = advantage == player_data_dict.end() ? 0 : advantage->second;
        // for block/hit reactions startup is 0 but the raw timer still counts
        // the frames already spent in the reaction
        frames_til_next_move = recovery - raw_move_timer;
        char_id = static_cast<MoveInfoEnums::CharacterCodes>(player_data_dict.at("char_id"));
        throw_tech = static_cast<MoveInfoEnums::ThrowTechs>(
            static_cast<uint32_t>(player_data_dict.at("throw_tech")));
        // Match Python's safeEnum: unrelated/unknown field values are NONE,
        // not a throw break. Otherwise Heat captures can enter get_throw_break.
        switch (throw_tech) {
        case MoveInfoEnums::ThrowTechs::TE1:
        case MoveInfoEnums::ThrowTechs::TE2:
        case MoveInfoEnums::ThrowTechs::TE1_2:
        case MoveInfoEnums::ThrowTechs::BROKEN_ThrowTechs:
            break;
        default:
            throw_tech = MoveInfoEnums::ThrowTechs::NONE;
        }
        input_direction = static_cast<MoveInfoEnums::InputDirectionCodes>(player_data_dict.at("input_direction"));
        input_button = static_cast<MoveInfoEnums::InputAttackCodes>(
            player_data_dict.at("input_attack") % static_cast<int>(MoveInfoEnums::InputAttackCodes::xRAGE));
        stun_state = static_cast<MoveInfoEnums::StunStates>(player_data_dict.at("stun_type"));
        hit_outcome = static_cast<MoveInfoEnums::HitOutcome>(player_data_dict.at("hit_outcome"));
    }
};

class GameSnapshot {
public:
    std::shared_ptr<PlayerSnapshot> p1;
    std::shared_ptr<PlayerSnapshot> p2;
    int frame_count;
    bool facing_bool;
    std::optional<CameraSnapshot> camera;

    std::optional<WorldPoint> fighter_midpoint() const {
        const auto& a = p1->body_position;
        const auto& b = p2->body_position;
        if (!a || !b || !a->valid() || !b->valid()) return std::nullopt;
        return WorldPoint{(a->x + b->x) * .5f, (a->y + b->y) * .5f, (a->z + b->z) * .5f};
    }

    GameSnapshot(std::shared_ptr<PlayerSnapshot> p1,
        std::shared_ptr<PlayerSnapshot> p2,
        int frame_count,
        bool facing_bool)
        : p1(p1), p2(p2), frame_count(frame_count), facing_bool(facing_bool) {
    }
};
