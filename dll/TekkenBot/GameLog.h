#pragma once

#include <vector>
#include <map>
#include <string>
#include <memory>
#include <optional>
#include "GameSnapshot.h"
#include "GameReader.h"
#include "MoveInfoEnums.h"
#include "../namespaces.h"

class GameLog {
private:
    // History and matching windows are measured in game frames, not milliseconds.
    static constexpr int HistoryFrames = 3000;          // Retained rollback snapshots.
    static constexpr int StanceSearchFrames = 60;       // Find the originating strike across a stance change.
    static constexpr int PublicationFrames = 180;       // Associate late FA with its original contact.
    static constexpr int ContactWaitFrames = 60;        // Fall back if a predicted contact route never publishes.
    static constexpr int HandoffWaitFrames = 3;         // Briefly hold the ring for an imminent recovery transition.
    static constexpr int ThrowBreakWaitFrames = 30;     // Bound the wait for a confirmed break result.
    static constexpr int ProjectileWaitFrames = 180;    // Delayed contact may follow its source by several seconds.
    static constexpr int HeatWaitFrames = 240;          // Allow the Heat Engager run-in to complete.
    void* obj;  // Equivalent to Python's typing.Any
    std::vector<std::shared_ptr<GameSnapshot>> state_log;
    std::map<bool, int> pending;
    std::map<bool, Entry> pending_whiff_estimate;
    std::map<bool, std::shared_ptr<PlayerSnapshot>> pending_source;
    using MoveKey = std::pair<int, int>;
    std::map<MoveKey, int> action_frames;
    std::map<bool, std::pair<MoveKey, int>> last_action_field;
    struct PendingHeat {
        std::shared_ptr<GameSnapshot> started;
        Entry entry;
    };
    std::map<bool, PendingHeat> pending_heat;
    std::map<bool, PendingHeat> pending_break;
    std::map<bool, PendingHeat> pending_handoff;
    std::map<bool, PendingHeat> pending_contact_publication;
    std::map<bool, PendingHeat> pending_wall;
    enum class WaitFor { Route, PairedHit, PairedRedirect, GuardRoute, OptionalRecovery, TerminalRoute, CarryRoute, ActionField, Escape, ThrowRelease, MountedPair, GroundRecovery, LaunchFreeze, ImpactFreeze, Endpoints };
    struct DeferredFA {
        PendingHeat contact;
        WaitFor phase;
        int attacker_id, receiver_id, boundary;
        bool from_strike;
        std::optional<int> attack_end, reaction_end;
        std::optional<uint64_t> ring_id;
    };
    std::map<bool, DeferredFA> deferred_fa;
    struct PendingProjectile {
        std::shared_ptr<GameSnapshot> started;
        std::shared_ptr<PlayerSnapshot> source;
    };
    std::map<bool, PendingProjectile> pending_projectile;
    struct RecentEntry {
        std::shared_ptr<GameSnapshot> snapshot;
        Entry entry;
    };
    std::map<bool, RecentEntry> recent_entries;
    struct PendingFlight {
        std::shared_ptr<GameSnapshot> contact;
        Entry entry;
        uint64_t text_id;
    };
    std::map<bool, PendingFlight> flights;
    std::map<bool, int> last_finished_flight;
    struct VisualOwner {
        int frame = -1;
        uint64_t id = 0, render_id = 0;
        std::optional<std::string> revision;
    };
    VisualOwner latest_visual[2];

    void note_contact(bool side, int frame) {
        auto& owner = latest_visual[side];
        if (frame > owner.frame) owner = {frame};
    }

    uint64_t start_visual(bool side, int frame, const std::string& value,
        const std::optional<ScreenAnchor>& anchor, const std::string& hit_type,
        const std::optional<WorldPoint>& origin) {
        note_contact(side, frame);
        auto& owner = latest_visual[side];
        if (owner.frame != frame) return 0; // A delayed route from an older contact.
        if (!owner.id) owner.id = owner.render_id = overlay::AddFlyingText(value, anchor, hit_type, origin);
        else if (!value.empty()) update_visual(side, owner.id, value);
        return owner.id;
    }
    void finish_flight(bool side) {
        auto it = flights.find(side);
        if (it == flights.end()) return;
        auto& flight = it->second;
        last_finished_flight[side] = flight.contact->frame_count;
        const auto& entry = flight.entry;
        if (!entry.fa.empty()) {
            console::AddLog(std::format("{} char: {}({}) move_id:{} hit_type:{} complex_state:{} fa:{}",
                (side ? "p1: " : "p2: "), entry.char_name, entry.char_id,
                entry.move_id, entry.hit_type, entry.complex_state, entry.fa));
        }
        flights.erase(it);
    }

    void revise_flight(bool side, const RecentEntry& owner, const std::string& value) {
        auto it = flights.find(side);
        if (it != flights.end() && it->second.contact == owner.snapshot && it->second.entry.fa != value) {
            it->second.text_id = update_visual(side, it->second.text_id, value);
            it->second.entry.fa = value;
        }
    }

    uint64_t update_visual(bool side, uint64_t id, const std::string& value) {
        auto& owner = latest_visual[side];
        if (!id || id != owner.id) return 0;
        // A later event in this simulation frame can still register the next hit.
        owner.revision = value;
        return owner.id;
    }

    void flush_visual_revisions() {
        for (auto& owner : latest_visual) {
            if (!owner.revision) continue;
            const auto& frame = *state_log.back();
            auto origin = frame.fighter_midpoint();
            auto anchor = origin && frame.camera ? frame.camera->project(*origin) : std::nullopt;
            owner.render_id = overlay::UpdateFlyingText(owner.render_id, *owner.revision, anchor, origin);
            owner.revision.reset();
        }
    }

    void finish_recovered_flights() {
        for (bool side : {false, true}) {
            auto it = flights.find(side);
            if (it == flights.end()) continue;
            const auto& start = it->second.contact;
            const auto& actor = side ? start->p1 : start->p2;
            const auto& target = side ? start->p2 : start->p1;
            const auto a = get(side), d = get(!side);
            // A stance handoff ends the attack animation but not the defender's
            // blockstun. Let both timelines settle before logging the final value.
            bool a_done = a->move_id != actor->move_id || a->frames_til_next_move <= 0;
            bool d_done = d->frames_til_next_move <= 0 ||
                (d->move_id != target->move_id &&
                 d->complex_state != MoveInfoEnums::ComplexMoveStates::RECOVERING &&
                 d->complex_state != MoveInfoEnums::ComplexMoveStates::BLOCK);
            if ((a_done && d_done) || state_log.back()->frame_count - start->frame_count > PublicationFrames)
                finish_flight(side);
        }
    }
    std::optional<RecentEntry> native_contact;
    bool native_side = false;
    struct RecentPublication {
        RecentEntry displayed;
        std::shared_ptr<PlayerSnapshot> previous;
        bool from_strike;
    };
    std::map<bool, RecentPublication> recent_publications;
    std::map<bool, std::pair<int, int>> finished_attacks;
    ThrowTimelineTracker throw_timeline;
    void (*trace_calculation)(const std::string&) = nullptr;

public:
    explicit GameLog(void (*trace)(const std::string&) = nullptr) : obj(nullptr), trace_calculation(trace) {}

    std::shared_ptr<PlayerSnapshot> get(bool is_p1, int frames_ago = 0) {
        if (state_log.size() <= frames_ago) {
            return nullptr;
        }
        auto state = state_log[state_log.size() - 1 - frames_ago];
        return is_p1 ? state->p1 : state->p2;
    }

    void update(std::shared_ptr<GameReader> game_reader) {
        //auto overlay = TekkenBot420::getInstance()->overlay;
        //overlay->update_location(game_reader);
        auto game_snapshot = game_reader->get_updated_state(0);

        if (game_snapshot != nullptr) {
            if (state_log.empty() || game_snapshot->frame_count != state_log.back()->frame_count) {
                if (!state_log.empty()) {
                    int frames_lost = game_snapshot->frame_count - state_log.back()->frame_count - 1;
                    int missed_states = std::min(7, frames_lost);

                    for (int i = 0; i < missed_states; i++) {
                        auto dropped_state = game_reader->get_updated_state(missed_states - i);
                        if (dropped_state != nullptr) {
                            track_gamedata(dropped_state);
                        }
                    }
                }
                track_gamedata(game_snapshot);
            }
        }
    }

    void track_gamedata(std::shared_ptr<GameSnapshot> game_snapshot) {
        //auto overlay = TekkenBot420::getInstance()->overlay;
        if (!state_log.empty() && state_log.back()->frame_count == game_snapshot->frame_count) {
            return;
        }

        if (!state_log.empty() && game_snapshot->frame_count < state_log.back()->frame_count) {
            state_log.clear();
            pending.clear();
            pending_whiff_estimate.clear();
            pending_source.clear();
            pending_heat.clear();
            pending_break.clear();
            pending_handoff.clear();
            pending_contact_publication.clear();
            pending_wall.clear();
            deferred_fa.clear();
            pending_projectile.clear();
            recent_entries.clear();
            native_contact.reset();
            flights.clear();
            last_finished_flight.clear();
            for (auto& owner : latest_visual) owner = {};
            recent_publications.clear();
            finished_attacks.clear();
            last_action_field.clear();
            throw_timeline.reset();
            overlay::ClearThrowTimelines();
        }
        state_log.push_back(game_snapshot);
        const auto timelines = throw_timeline.update(game_snapshot);
        for (int side = 0; side < 2; ++side) {
            if (timelines[side]) overlay::UpdateThrowTimeline(side, *timelines[side]);
        }
        track_action_frame(true, game_snapshot->p1);
        track_action_frame(false, game_snapshot->p2);

        void* debug_obj = nullptr;  // For debugging
        if (debug_obj != obj) {
            //std::cout << game_snapshot->frame_count << " " << debug_obj << std::endl;
            obj = debug_obj;
        }

        //overlay->update_state(shared_from_this());
        //Record::record_if_activated();
        update_state();

        if (state_log.size() > HistoryFrames) {
            state_log.erase(state_log.begin());
        }
    }

    void update_state() {
        read_player_state(true);
        read_player_state(false);
        refresh_native_contact();
        flush_visual_revisions();
        finish_recovered_flights();
    }

    static std::optional<int> native_pair(const GameSnapshot& frame, bool side) {
        const auto& a = side ? frame.p1 : frame.p2;
        const auto& d = side ? frame.p2 : frame.p1;
        if (a->native_fa && d->native_fa && *a->native_fa != PlayerSnapshot::BlankFA &&
            *d->native_fa != PlayerSnapshot::BlankFA && *a->native_fa == -*d->native_fa)
            return a->native_fa;
        return {};
    }

    // The slot persists after contact. Accept only a publication edge belonging
    // to this contact, never an old number merely because both signs agree.
    std::optional<int> contact_fa(bool side, int first_frame) const {
        const auto value = native_pair(*state_log.back(), side);
        if (!value) return {};
        for (size_t i = state_log.size() - 1; i > 0; --i) {
            const auto& now = *state_log[i];
            const auto& prev = *state_log[i - 1];
            if (now.frame_count < first_frame || prev.frame_count + 1 != now.frame_count) break;
            if (native_pair(prev, side) != value) return value;
        }
        return {};
    }

    void refresh_native_contact() {
        if (!native_contact || state_log.size() < 2) return;
        const auto& frame = *state_log.back();
        const auto& origin = *native_contact->snapshot;
        const auto a = get(native_side), d = get(!native_side);
        const auto prev = get(native_side, 1);
        const auto prev_defender = get(!native_side, 1);
        // A new block reaction can publish one tick before the pending
        // strike is displayed. Leave that publication for the new contact.
        // Guard can start in a transitional animation before BLOCK. Retire
        // the previous contact at the outcome edge: otherwise the new slot
        // can revise the old label one tick before the new label is created.
        const auto blocked = [](const auto& p) {
            return p->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_STANDING ||
                   p->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_CROUCHING;
        };
        const bool next_block = frame.frame_count > origin.frame_count &&
            a->startup > 0 && a->raw_move_timer >= a->startup &&
            ((!blocked(prev_defender) && blocked(d)) ||
            (d->complex_state == MoveInfoEnums::ComplexMoveStates::BLOCK &&
            d->raw_move_timer == 1 && (prev_defender->raw_move_timer > 1 ||
                prev_defender->move_id != d->move_id) &&
            !is_block_transition(prev_defender)));
        if (frame.frame_count - origin.frame_count > PublicationFrames ||
            next_block ||
            origin.p1->char_id != frame.p1->char_id || origin.p2->char_id != frame.p2->char_id ||
            a->damage_taken > prev->damage_taken ||
            (!a->startup && !d->startup && !native_pair(frame, native_side) &&
             a->hit_outcome == MoveInfoEnums::HitOutcome::NONE &&
             d->hit_outcome == MoveInfoEnums::HitOutcome::NONE &&
             d->complex_state != MoveInfoEnums::ComplexMoveStates::RECOVERING &&
             d->complex_state != MoveInfoEnums::ComplexMoveStates::BLOCK)) {
            native_contact.reset();
            return;
        }
        auto value = contact_fa(native_side, frame.frame_count);
        if (!value || d->startup || a->hit_outcome != MoveInfoEnums::HitOutcome::NONE) return;
        publish_advantage(native_side, *native_contact, *value, false);
        native_contact->entry.fa = (*value > 0 ? "+" : "") + std::to_string(*value);
        recent_entries.erase(native_side);
        recent_publications.erase(native_side);
    }

    void refresh_late_stance(bool is_p1) {
        auto recent = recent_entries.find(is_p1);
        if (recent == recent_entries.end()) return;
        const auto& snapshot = recent->second.snapshot;
        auto source = is_p1 ? snapshot->p1 : snapshot->p2;
        auto target = is_p1 ? snapshot->p2 : snapshot->p1;
        auto attacker = get(is_p1);
        auto receiver = get(!is_p1);
        int age = state_log.back()->frame_count - snapshot->frame_count;
        if (age < 0 || age > StanceSearchFrames || attacker->char_id != source->char_id ||
            uses_attack_exit(source, target) ||
            receiver->char_id != target->char_id || receiver->move_id != target->move_id ||
            receiver->raw_move_timer < target->raw_move_timer) {
            recent_entries.erase(recent);
            return;
        }
        if (attacker->move_id == source->move_id ||
            (!get_action_frame(attacker) && !stance_block_remaining(is_p1, attacker, receiver, 0))) return;
        // The block reaction can outlive the attacker's stance transition.
        // Keep its confirmed value rather than treating stance entry as a new contact.
        if (target->complex_state == MoveInfoEnums::ComplexMoveStates::BLOCK &&
            receiver->published_frame_advantage != 0 &&
            recent->second.entry.fa == std::format("{:+}", -int64_t(receiver->published_frame_advantage)))
            return;
        auto transition = find_stance_attack(is_p1, attacker, 0);
        if (!transition || transition->first->move_id != source->move_id) {
            // Some direct recovery branches publish their own actionable
            // endpoint, including ones which carry the attack timer forward.
            auto previous = get(is_p1, 1);
            if (!previous || previous->move_id != source->move_id || previous->startup <= 0 ||
                attacker->startup != 0 ||
                attacker->hit_outcome != MoveInfoEnums::HitOutcome::NONE ||
                attacker->stun_state != MoveInfoEnums::StunStates::NONE ||
                previous->raw_move_timer >= previous->recovery ||
                attacker->actionable_frame == previous->actionable_frame ||
                attacker->actionable_frame <= 0 || attacker->actionable_frame >= attacker->recovery ||
                receiver->hit_outcome != target->hit_outcome) return;
            bool blocked = receiver->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_STANDING ||
                           receiver->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_CROUCHING;
            bool shorter_on_block = blocked && attacker->raw_move_timer == 1 && attacker->recovery < previous->recovery;
            bool continued_recovery = previous->raw_move_timer >= previous->startup &&
                attacker->raw_move_timer == previous->raw_move_timer + 1 &&
                attacker->actionable_frame > attacker->raw_move_timer &&
                (blocked || receiver->hit_outcome == MoveInfoEnums::HitOutcome::NORMAL_HIT_STANDING ||
                 receiver->hit_outcome == MoveInfoEnums::HitOutcome::NORMAL_HIT_CROUCHING);
            if (!shorter_on_block && !continued_recovery) return;
        }
        auto& entry = recent->second.entry;
        entry.fa = get_fa(is_p1, attacker, receiver);
        auto publication = recent_publications.find(is_p1);
        if (publication != recent_publications.end() &&
            publication->second.displayed.snapshot == recent->second.snapshot) {
            publication->second.displayed.entry.fa = entry.fa;
        }
        revise_flight(is_p1, recent->second, entry.fa);
        if (trace_calculation) trace_calculation(entry.fa);
        recent_entries.erase(recent);
    }

    struct FramePublication {
        RecentEntry displayed;
        int advantage;
        bool confirmed_block_endpoint;
    };

    void refresh_published_advantage(bool is_p1, std::optional<FramePublication>& result) {
        auto recent = recent_publications.find(is_p1);
        if (recent == recent_publications.end()) return;
        auto& displayed = recent->second.displayed;
        const auto& snapshot = displayed.snapshot;
        auto source = is_p1 ? snapshot->p1 : snapshot->p2;
        auto target = is_p1 ? snapshot->p2 : snapshot->p1;
        auto attacker = get(is_p1);
        auto receiver = get(!is_p1);
        auto previous = recent->second.previous;
        int age = state_log.back()->frame_count - snapshot->frame_count;
        bool timer_reset = attacker->raw_move_timer < previous->raw_move_timer;
        if (attacker->move_id != previous->move_id && previous->move_id == source->move_id &&
            source->startup > 0 && previous->raw_move_timer >= previous->recovery && attacker->startup == 0) {
            finished_attacks[is_p1] = { snapshot->frame_count,
                state_log[state_log.size() - 2]->frame_count + previous->frames_til_next_move };
        }
        auto finished = finished_attacks.find(is_p1);
        bool attack_finished = finished != finished_attacks.end() && finished->second.first == snapshot->frame_count;
        auto previous_receiver = get(!is_p1, 1);
        // A paired throw may release the receiver into another compulsory
        // animation. Its duration was not part of the initial timer delta.
        if (displayed.entry.hit_type == "THROW" && source->startup == 0 &&
            target->recovery_exit.destination >= 0 && target->recovery_exit.destination < cancel_format::FirstAlias &&
            attacker->char_id == source->char_id && receiver->char_id == target->char_id &&
            attacker->move_id == source->move_id && attacker->startup == 0 &&
            age >= 0 && age <= target->recovery + ThrowBreakWaitFrames &&
            previous_receiver && previous_receiver->move_id == target->move_id) {
            if (receiver->move_id == target->move_id) {
                recent->second.previous = attacker;
                return;
            }
            if (receiver->move_id == target->recovery_exit.destination && receiver->raw_move_timer == 1 &&
                previous_receiver->frames_til_next_move == 0 && receiver->startup == 0) {
                result = FramePublication{displayed, receiver->frames_til_next_move - attacker->frames_til_next_move, false};
                recent_publications.erase(recent);
                return;
            }
        }
        // Buffered movement or a strike can replace the dash at its endpoint,
        // before the game writes the signed FA pair. Measure both players on
        // the last dash frame; the new move's recovery belongs to the next action.
        if (age > 0 && age <= PublicationFrames && !attack_finished && recent->second.from_strike &&
            attacker->char_id == source->char_id && receiver->char_id == target->char_id &&
            previous->move_id != source->move_id && previous->startup == 0 &&
            previous->recovery > 0 && previous->raw_move_timer == previous->recovery &&
            previous->actionable_frame <= 0 && !previous->neutral_attack_frame &&
            attacker->move_id != previous->move_id && attacker->raw_move_timer == 1 &&
            attacker->hit_outcome == MoveInfoEnums::HitOutcome::NONE &&
            state_log.back()->frame_count - state_log[state_log.size() - 2]->frame_count == 1 &&
            previous_receiver && previous_receiver->move_id == target->move_id &&
            receiver->move_id == target->move_id && previous_receiver->hit_outcome == target->hit_outcome &&
            receiver->hit_outcome == target->hit_outcome &&
            (target->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_STANDING ||
             target->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_CROUCHING) &&
            receiver->complex_state == MoveInfoEnums::ComplexMoveStates::BLOCK &&
            previous_receiver->frames_til_next_move > 0 &&
            receiver->raw_move_timer == previous_receiver->raw_move_timer + 1 &&
            receiver->recovery == previous_receiver->recovery) {
            result = FramePublication{ displayed, previous_receiver->frames_til_next_move, true };
            recent_publications.erase(recent);
            return;
        }
        if (age < 0 || age > PublicationFrames || attacker->char_id != source->char_id ||
            receiver->char_id != target->char_id ||
            (receiver->hit_outcome == MoveInfoEnums::HitOutcome::NONE &&
             (source->startup == 0 || target->hit_outcome == MoveInfoEnums::HitOutcome::NONE ||
              receiver->complex_state != MoveInfoEnums::ComplexMoveStates::RECOVERING)) ||
            attacker->hit_outcome != MoveInfoEnums::HitOutcome::NONE ||
            (attack_finished && attacker->startup > 0) ||
            (!attack_finished && (
                attacker->move_id == static_cast<int>(MoveInfoEnums::UniversalMoves::STANDING) ||
                attacker->move_id == static_cast<int>(MoveInfoEnums::UniversalMoves::CROUCHING) ||
                (timer_reset && (attacker->startup > 0 || attacker->move_id == previous->move_id))))) {
            recent_publications.erase(recent);
            return;
        }
        recent->second.previous = attacker;
        int published = attacker->published_frame_advantage;
        int remaining_a = stance_block_remaining(is_p1, attacker, receiver, 0)
            .value_or(attacker->frames_til_next_move);
        if (attack_finished) remaining_a = finished->second.second - state_log.back()->frame_count;
        int remaining_d = receiver->frames_til_next_move;
        int advantage = remaining_d - remaining_a;
        // A face-down screw can hold the reaction timer after impact. A
        // subsequent engine publication includes that hold, whereas the
        // contact advantage uses the original face-down recovery.
        if (target->hit_outcome == MoveInfoEnums::HitOutcome::SCREW &&
            target->recovery_exit.destination == cancel_format::FaceDownExitAlias &&
            receiver->move_id == target->move_id && attacker->move_id == source->move_id &&
            receiver->raw_move_timer - target->raw_move_timer < attacker->raw_move_timer - source->raw_move_timer)
            return;
        if (displayed.entry.fa.empty() && target->recovery_exit.fork_frame > 0) {
            // Keep the impact ring, but publish only after the actual route
            // (including a forced handoff in its recovery) is known.
            if (receiver->move_id == target->move_id &&
                receiver->raw_move_timer <= target->recovery_exit.fork_frame) return;
            if (receiver->move_id == target->recovery_exit.fork_target &&
                receiver->handoff.frame > 0 && receiver->raw_move_timer <= receiver->handoff.frame) return;
            if (receiver->move_id == target->move_id) advantage += receiver->recovery_exit.landing_tick;
            result = FramePublication{displayed, advantage, false};
            recent_publications.erase(recent);
            return;
        }
        if (displayed.entry.fa == "KND" && receiver->knockdown_check_end > 0 &&
            receiver->raw_move_timer == receiver->knockdown_check_end + 1 &&
            receiver->move_id == target->move_id && receiver->hit_outcome == target->hit_outcome &&
            attacker->startup > 0 && attacker->move_id == source->move_id &&
            remaining_a > 0 && remaining_d > 0) {
            result = FramePublication{displayed, advantage, false};
            recent_publications.erase(recent);
            return;
        }
        // On a dash hit the impact freeze advances the players' timers
        // more slowly than the frame clock. Measure at dash entry instead
        // of retaining the parent strike's recovery estimate.
        if (recent->second.from_strike && previous->move_id == source->move_id &&
            previous->startup > 0 && attacker->move_id != previous->move_id &&
            attacker->startup == 0 && attacker->raw_move_timer == 1 && remaining_a > 0 &&
            attacker->recovery_exit.destination == cancel_format::IdleAlias &&
            attacker->complex_state == MoveInfoEnums::ComplexMoveStates::SS &&
            receiver->move_id == target->move_id && receiver->hit_outcome == target->hit_outcome &&
            (receiver->hit_outcome == MoveInfoEnums::HitOutcome::NORMAL_HIT_STANDING ||
             receiver->hit_outcome == MoveInfoEnums::HitOutcome::COUNTER_HIT_STANDING) &&
            receiver->raw_move_timer > target->raw_move_timer && remaining_d > 0 &&
            receiver->raw_move_timer - target->raw_move_timer < age) {
            result = FramePublication{displayed, advantage, false};
            recent_publications.erase(recent);
            return;
        }
        // A timer-preserving landing replaces the airborne attack's recovery
        // on contact. Its final tick already belongs to the grounded exit.
        if (previous->move_id == source->move_id && attacker->move_id != previous->move_id &&
            previous->startup > 0 && attacker->startup == 0 &&
            attacker->raw_move_timer == previous->raw_move_timer + 1 &&
            attacker->recovery_exit.destination == cancel_format::FaceUpLandingAlias &&
            attacker->simple_state == MoveInfoEnums::SimpleMoveStates::GROUND_FACEUP &&
            receiver->move_id == target->move_id && receiver->hit_outcome == target->hit_outcome &&
            receiver->frames_til_next_move > 0) {
            result = FramePublication{displayed, advantage + 1, false};
            recent_publications.erase(recent);
            return;
        }
        bool shortened_recovery = receiver->hit_outcome == MoveInfoEnums::HitOutcome::NONE &&
            receiver->complex_state == MoveInfoEnums::ComplexMoveStates::RECOVERING &&
            previous_receiver && receiver->recovery < previous_receiver->recovery &&
            previous_receiver->hit_outcome == MoveInfoEnums::HitOutcome::NONE &&
            receiver->raw_move_timer > previous_receiver->raw_move_timer &&
            (attack_finished || attacker->move_id == source->move_id);
        bool paired_animation = attacker->move_id != source->move_id && receiver->move_id != target->move_id &&
            attacker->startup == 0 && receiver->startup == 0 &&
            attacker->raw_move_timer == 1 && receiver->raw_move_timer == 1 &&
            attacker->recovery > source->recovery && receiver->recovery > target->recovery &&
            receiver->simple_state == MoveInfoEnums::SimpleMoveStates::JUGGLED &&
            receiver->hit_outcome != MoveInfoEnums::HitOutcome::NONE;
        // A blocked Heat Dash can publish after the dash recovery endpoint.
        // The signed pair then counts only the blockstun still remaining;
        // keep the elapsed actionable frames in the displayed advantage.
        bool late_block_publication = remaining_d > 0 && !attack_finished &&
            recent->second.from_strike && attacker->startup == 0 && attacker->move_id != source->move_id &&
            attacker->frames_til_next_move == remaining_a &&
            receiver->move_id == target->move_id && receiver->hit_outcome == target->hit_outcome &&
            receiver->complex_state == MoveInfoEnums::ComplexMoveStates::BLOCK &&
            (receiver->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_STANDING ||
             receiver->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_CROUCHING);
        bool published_matches = published == advantage ||
            (remaining_a < 0 && (receiver->hit_outcome == MoveInfoEnums::HitOutcome::NONE || late_block_publication) &&
             published == std::max(0, remaining_d) - std::max(0, remaining_a));
        // Follow recovery resets and timer-preserving multi-hit continuations.
        // Require a fresh signed pair corroborated by both recovery timers.
        if (!(paired_animation || shortened_recovery) && (published == source->published_frame_advantage ||
            static_cast<int64_t>(published) != -static_cast<int64_t>(receiver->published_frame_advantage) ||
            !published_matches)) return;
        auto projectile = pending_projectile.find(is_p1);
        if (projectile != pending_projectile.end() &&
            projectile->second.started->frame_count >= snapshot->frame_count &&
            projectile->second.source->move_id == attacker->move_id) {
            // This continuation is already represented by the parent label.
            pending_projectile.erase(projectile);
        }
        result = FramePublication{ displayed, advantage, late_block_publication && remaining_a < 0 };
        recent_publications.erase(recent);
    }

    void publish_advantage(bool is_p1, const RecentEntry& displayed, int advantage, bool confirmed_block_endpoint) {
        std::string value = (advantage > 0 ? "+" : "") + std::to_string(advantage);
        // A new hit of a string may already have emitted this value on this
        // exact frame. Prefer its contact label (and ring) to a second flight.
        auto current = recent_entries.find(is_p1);
        if (current != recent_entries.end() && current->second.snapshot == state_log.back() &&
            current->second.entry.fa == value) return;
        // A confirmed dash endpoint is a separate event even when the initial
        // estimate was already correct. Its publication is consumed once.
        if (confirmed_block_endpoint || displayed.entry.fa != value) {
            revise_flight(is_p1, displayed, value);
            if (trace_calculation) trace_calculation(value);
            auto stance = recent_entries.find(is_p1);
            if (stance != recent_entries.end() && stance->second.snapshot == displayed.snapshot) {
                stance->second.entry.fa = value;
            }
        }
    }

    void read_player_state(bool is_p1) {
        std::optional<FramePublication> publication;
        read_frame_events(is_p1, publication);
        if (publication) publish_advantage(is_p1, publication->displayed,
            publication->advantage, publication->confirmed_block_endpoint);
    }

    void read_frame_events(bool is_p1, std::optional<FramePublication>& publication) {
        auto attacker_now = get(is_p1);
        auto receiver_now = get(!is_p1);
        auto previous = get(is_p1, 1);
        auto target_before = get(!is_p1, 1);
        if (previous && target_before && attacker_now->recovery_exit.paired_button_frame &&
            attacker_now->raw_move_timer == 1 && receiver_now->raw_move_timer == 1 &&
            !attacker_now->startup && !receiver_now->startup && previous->move_id != attacker_now->move_id &&
            receiver_now->move_id != target_before->move_id &&
            receiver_now->complex_state == MoveInfoEnums::ComplexMoveStates::RECOVERING) {
            auto source = previous->startup ? previous : get(is_p1, 2);
            if (source && source->startup > 0) {
                auto wait = deferred_fa.find(is_p1);
                bool held = wait != deferred_fa.end() && wait->second.phase == WaitFor::PairedRedirect &&
                    previous->recovery_exit.paired_redirect == attacker_now->move_id;
                auto label = held ? wait->second.contact.entry : build(is_p1, source);
                auto ring = held ? wait->second.ring_id : std::nullopt;
                int fa = receiver_now->recovery - attacker_now->recovery_exit.paired_button_frame;
                label.fa = (fa > 0 ? "+" : "") + std::to_string(fa);
                pending.erase(is_p1);
                pending_source.erase(is_p1);
                pending_contact_publication.erase(is_p1);
                deferred_fa.erase(is_p1);
                display_contact(is_p1, label, state_log.back(), true, held, ring);
                recent_entries.erase(is_p1);
                recent_publications.erase(is_p1);
                return;
            }
        }
        // A held-forward recovery can reset the attack clock after the
        // contact. Its own endpoint applies only if that branch was taken.
        if (previous && target_before && previous->attack_routes.forward_recovery.target == attacker_now->move_id &&
            attacker_now->raw_move_timer == 1 && !attacker_now->startup &&
            receiver_now->move_id == target_before->move_id && receiver_now->raw_move_timer <= 5 &&
            (receiver_now->simple_state == MoveInfoEnums::SimpleMoveStates::JUGGLED ||
             receiver_now->complex_state == MoveInfoEnums::ComplexMoveStates::BLOCK)) {
            auto label = build(is_p1, previous);
            int fa = receiver_now->frames_til_next_move - attacker_now->frames_til_next_move;
            label.fa = fa > 0 ? std::format("+{}", fa) : std::to_string(fa);
            auto wait = deferred_fa.find(is_p1);
            auto ring = wait != deferred_fa.end() && wait->second.attacker_id == previous->move_id ?
                wait->second.ring_id : std::nullopt;
            deferred_fa.erase(is_p1);
            pending_contact_publication.erase(is_p1);
            pending.erase(is_p1);
            pending_source.erase(is_p1);
            display_contact(is_p1, label, state_log.back(), true, true, ring);
            recent_entries.erase(is_p1);
            recent_publications.erase(is_p1);
            return;
        }
        auto mounted = deferred_fa.find(is_p1);
        bool mounted_transition = mounted != deferred_fa.end() &&
            (mounted->second.phase == WaitFor::ThrowRelease || mounted->second.phase == WaitFor::MountedPair) &&
            previous && target_before && previous->attack_type == MoveInfoEnums::AttackType::THROW &&
            attacker_now->move_id != previous->move_id && receiver_now->move_id != target_before->move_id &&
            attacker_now->raw_move_timer == 1 && receiver_now->raw_move_timer == 1 &&
            !attacker_now->startup && !receiver_now->startup &&
            receiver_now->simple_state == MoveInfoEnums::SimpleMoveStates::GROUND_FACEUP &&
            attacker_now->complex_state == MoveInfoEnums::ComplexMoveStates::RECOVERING &&
            receiver_now->complex_state == MoveInfoEnums::ComplexMoveStates::RECOVERING;
        if (mounted_transition) {
            auto& wait = mounted->second;
            wait.contact.started = state_log.back();
            wait.contact.entry.move_id = std::to_string(attacker_now->move_id);
            wait.phase = WaitFor::MountedPair;
            wait.attacker_id = attacker_now->move_id;
            wait.receiver_id = receiver_now->move_id;
            return;
        }
        // A successful reversal can hand both fighters to non-striking
        // recoveries. The buffered counterattack opens before neutral.
        if (previous && target_before && attacker_now->recovery_exit.buffered_attack_frame &&
            previous->recovery_exit.destination == attacker_now->move_id &&
            target_before->recovery_exit.destination == receiver_now->move_id &&
            previous->move_id != attacker_now->move_id && target_before->move_id != receiver_now->move_id &&
            attacker_now->raw_move_timer == 1 && receiver_now->raw_move_timer == 1 &&
            !attacker_now->startup && !receiver_now->startup && target_before->simple_state ==
                MoveInfoEnums::SimpleMoveStates::GROUND_FACEUP && receiver_now->recovery_exit.destination == cancel_format::IdleAlias) {
            auto label = build(is_p1, previous);
            label.move_id = std::to_string(previous->move_id);
            label.hit_type = "PARRY";
            label.contact = true;
            int fa = receiver_now->recovery - attacker_now->recovery_exit.buffered_attack_frame;
            label.fa = fa > 0 ? std::format("+{}", fa) : std::to_string(fa);
            display_contact(is_p1, label, state_log.back(), false, true);
            recent_entries.erase(is_p1);
            recent_publications.erase(is_p1);
            return;
        }
        resolve_deferred_fa(is_p1);
        if (previous && target_before && previous->attack_type == MoveInfoEnums::AttackType::THROW &&
            (target_before->throw_tech == MoveInfoEnums::ThrowTechs::TE1 ||
             target_before->throw_tech == MoveInfoEnums::ThrowTechs::TE2 ||
             target_before->throw_tech == MoveInfoEnums::ThrowTechs::TE1_2) &&
            receiver_now->throw_tech == MoveInfoEnums::ThrowTechs::BROKEN_ThrowTechs &&
            attacker_now->move_id != previous->move_id && receiver_now->move_id != target_before->move_id &&
            attacker_now->startup == 0 && receiver_now->startup == 0) {
            auto break_entry = build(is_p1, previous);
            break_entry.move_id = "br: " + MoveInfoEnums::SafeEnum<MoveInfoEnums::ThrowTechs>::to_string(target_before->throw_tech);
            pending_break[is_p1] = { state_log.back(), break_entry };
            // The break consumes this contact. A startup/whiff estimate
            // queued for its parent must not fire in the escape animation.
            pending.erase(is_p1);
            pending_source.erase(is_p1);
            pending_whiff_estimate.erase(is_p1);
            pending_projectile.erase(is_p1);
            pending_contact_publication.erase(is_p1);
            pending_handoff.erase(is_p1);
            deferred_fa.erase(is_p1);
        }
        refresh_published_advantage(is_p1, publication);
        refresh_late_stance(is_p1);
        auto wall = pending_wall.find(is_p1);
        if (wall != pending_wall.end()) {
            const auto& start = wall->second.started;
            auto source = is_p1 ? start->p1 : start->p2;
            auto target = is_p1 ? start->p2 : start->p1;
            int age = state_log.back()->frame_count - start->frame_count;
            bool same_strike = attacker_now->move_id == source->move_id && attacker_now->char_id == source->char_id &&
                attacker_now->raw_move_timer == source->raw_move_timer + age && receiver_now->char_id == target->char_id;
            if (!same_strike || receiver_now->move_id != target->move_id ||
                receiver_now->raw_move_timer != target->raw_move_timer + age ||
                receiver_now->raw_move_timer > target->wall_reaction.end) {
                Entry label = wall->second.entry;
                if (same_strike && receiver_now->move_id == target->wall_reaction.target &&
                    receiver_now->raw_move_timer == 1 && receiver_now->complex_state == MoveInfoEnums::ComplexMoveStates::BROKEN_54) {
                    // Measure the initial wall impact, before the shorter follow-up
                    // animation replaces it and advances its timer at a different rate.
                    int fa = receiver_now->frames_til_next_move - attacker_now->frames_til_next_move;
                    label.fa = (fa > 0 ? "+" : "") + std::to_string(fa);
                }
                display_contact(is_p1, label, start, true);
                pending_wall.erase(wall);
            }
        }
        auto delayed = pending_contact_publication.find(is_p1);
        if (delayed != pending_contact_publication.end()) {
            const auto& start = delayed->second.started;
            auto source = is_p1 ? start->p1 : start->p2;
            auto target = is_p1 ? start->p2 : start->p1;
            int age = state_log.back()->frame_count - start->frame_count;
            bool same_block = receiver_now->char_id == target->char_id && receiver_now->move_id == target->move_id &&
                receiver_now->hit_outcome == target->hit_outcome && receiver_now->raw_move_timer == target->raw_move_timer + age;
            bool in_parent = attacker_now->move_id == source->move_id &&
                attacker_now->raw_move_timer == source->raw_move_timer + age &&
                attacker_now->raw_move_timer <= source->contact_handoff.frame;
            bool in_route = attacker_now->startup == 0 && (attacker_now->move_id == source->contact_handoff.target ||
                (previous && previous->startup == 0 && previous->move_id != source->move_id));
            int value = attacker_now->published_frame_advantage;
            bool confirmed = same_block && in_route && value != source->published_frame_advantage &&
                int64_t(value) == -int64_t(receiver_now->published_frame_advantage) &&
                value == receiver_now->frames_til_next_move - attacker_now->frames_til_next_move;
            if (same_block && source->contact_handoff.delayed_hit && previous &&
                attacker_now->move_id == source->contact_handoff.target && attacker_now->startup == 0 &&
                previous->move_id == attacker_now->move_id && previous->actionable_frame <= 0 &&
                attacker_now->actionable_frame > attacker_now->raw_move_timer &&
                attacker_now->actionable_frame < attacker_now->recovery) {
                confirmed = true;
                value = receiver_now->frames_til_next_move - (attacker_now->actionable_frame - attacker_now->raw_move_timer);
            }
            bool continued = source->contact_handoff.buffered_target >= 0 &&
                attacker_now->move_id == source->contact_handoff.buffered_target &&
                attacker_now->char_id == source->char_id && previous && previous->move_id == source->move_id &&
                previous->raw_move_timer == source->contact_handoff.frame &&
                attacker_now->raw_move_timer == previous->raw_move_timer + 1;
            if (continued) {
                // The buffered button selected the continuation instead of
                // standalone recovery. Its contact has no independent FA.
                const auto& label = delayed->second.entry;
                const auto& camera = state_log.back()->camera;
                auto anchor = label.flying_origin && camera ? camera->project(*label.flying_origin) : std::nullopt;
                start_visual(is_p1, start->frame_count, "", anchor, label.hit_type, label.flying_origin);
                pending_contact_publication.erase(delayed);
            } else if (confirmed || age >= ContactWaitFrames || !same_block || attacker_now->char_id != source->char_id || (!in_parent && !in_route)) {
                Entry label = delayed->second.entry;
                if (confirmed) label.fa = (value > 0 ? "+" : "") + std::to_string(value);
                display_contact(is_p1, label, start, true);
                if (confirmed) {
                    recent_entries.erase(is_p1);
                    recent_publications.erase(is_p1);
                }
                pending_contact_publication.erase(delayed);
            }
        }
        auto held = pending_handoff.find(is_p1);
        if (held != pending_handoff.end()) {
            const auto& start = held->second.started;
            auto source = is_p1 ? start->p1 : start->p2;
            auto target = is_p1 ? start->p2 : start->p1;
            int age = state_log.back()->frame_count - start->frame_count;
            int wait = source->handoff.resets_at_recovery ?
                source->handoff.frame + 1 - source->raw_move_timer : HandoffWaitFrames;
            if (age >= wait || source->move_id != attacker_now->move_id ||
                receiver_now->move_id != target->move_id) {
                auto label = held->second.entry;
                if (source->handoff.resets_at_recovery && age == wait && attacker_now->char_id == source->char_id &&
                    attacker_now->move_id == source->handoff.target && attacker_now->startup == 0 &&
                    attacker_now->raw_move_timer == 1 && attacker_now->recovery > 1 &&
                    receiver_now->char_id == target->char_id && receiver_now->move_id == target->move_id &&
                    receiver_now->raw_move_timer == target->raw_move_timer + age) {
                    int fa = receiver_now->frames_til_next_move - attacker_now->frames_til_next_move;
                    label.fa = (fa > 0 ? "+" : "") + std::to_string(fa);
                }
                if (attacker_now->char_id == source->char_id && receiver_now->char_id == target->char_id &&
                    attacker_now->move_id == source->handoff.target && attacker_now->startup == 0 &&
                    attacker_now->raw_move_timer == source->raw_move_timer + age &&
                    attacker_now->actionable_frame > attacker_now->raw_move_timer &&
                    attacker_now->actionable_frame < attacker_now->recovery &&
                    receiver_now->move_id == target->move_id && receiver_now->hit_outcome == target->hit_outcome) {
                    label.fa = get_fa(is_p1, attacker_now, receiver_now);
                }
                display_contact(is_p1, label, start, true);
                pending_handoff.erase(held);
            }
        }
        Entry entry;
        bool resolved_heat = false;

        int pending_count = 0;
        auto pending_it = pending.find(is_p1);
        if (pending_it != pending.end()) {
            pending_count = pending_it->second;
        }

        auto heat = pending_heat.find(is_p1);
        auto projectile = pending_projectile.find(is_p1);
        auto broken = pending_break.find(is_p1);
        if (broken != pending_break.end()) {
            const auto& started = broken->second.started;
            auto source = is_p1 ? started->p1 : started->p2;
            auto target = is_p1 ? started->p2 : started->p1;
            int age = state_log.back()->frame_count - started->frame_count;
            if (age < 0 || age > ThrowBreakWaitFrames || attacker_now->char_id != source->char_id ||
                receiver_now->char_id != target->char_id || attacker_now->move_id != source->move_id ||
                receiver_now->move_id != target->move_id) {
                pending_break.erase(broken);
                return;
            }
            int advantage = receiver_now->frames_til_next_move - attacker_now->frames_til_next_move;
            if (attacker_now->raw_move_timer < 2 || receiver_now->raw_move_timer < 2 ||
                attacker_now->published_frame_advantage != advantage ||
                static_cast<int64_t>(receiver_now->published_frame_advantage) != -static_cast<int64_t>(advantage)) return;
            entry = broken->second.entry;
            pending_break.erase(broken);
            entry.fa = (advantage > 0 ? "+" : "") + std::to_string(advantage);
        }
        else if (projectile != pending_projectile.end()) {
            const auto& started = projectile->second.started;
            auto source = projectile->second.source;
            auto attacker = get(is_p1);
            auto receiver = get(!is_p1);
            auto target = is_p1 ? started->p2 : started->p1;
            int age = state_log.back()->frame_count - started->frame_count;
            if (age < 0 || age > ProjectileWaitFrames || attacker->char_id != source->char_id ||
                receiver->char_id != target->char_id ||
                attacker->move_id == static_cast<int>(MoveInfoEnums::UniversalMoves::STANDING) ||
                attacker->move_id == static_cast<int>(MoveInfoEnums::UniversalMoves::CROUCHING) ||
                (attacker->startup > 0 && attacker->move_id != source->move_id)) {
                pending_projectile.erase(projectile);
                return;
            }
            // Category 0x100003 has delayed contact and chained recoveries.
            // Corroborate the final publication with both remaining timers.
            int expected = receiver->frames_til_next_move - attacker->frames_til_next_move;
            bool contact = receiver->hit_outcome != MoveInfoEnums::HitOutcome::NONE;
            bool restarted_recovery = attacker->startup == 0 && attacker->move_id != source->move_id &&
                attacker->raw_move_timer >= 2 && attacker->raw_move_timer < source->startup;
            bool same_attack = attacker->move_id == source->move_id &&
                attacker->raw_move_timer > source->startup;
            bool published_pair = attacker->published_frame_advantage != source->published_frame_advantage &&
                static_cast<int64_t>(attacker->published_frame_advantage) ==
                -static_cast<int64_t>(receiver->published_frame_advantage);
            bool launch = same_attack && contact &&
                (receiver->simple_state == MoveInfoEnums::SimpleMoveStates::JUGGLED ||
                 receiver->simple_state == MoveInfoEnums::SimpleMoveStates::KNOCKDOWN);
            if (!(launch || (contact && attacker->published_frame_advantage == expected &&
                (restarted_recovery || (same_attack && published_pair))))) {
                return;
            }
            pending_projectile.erase(projectile);
            entry = build(is_p1, source);
            if (launch) {
                entry.fa = receiver->simple_state == MoveInfoEnums::SimpleMoveStates::JUGGLED ? "JGL" : "KND";
            }
            else {
                entry.fa = (expected > 0 ? "+" : "") + std::to_string(expected);
            }
        }
        else if (heat != pending_heat.end()) {
            const auto& started = heat->second.started;
            auto attacker = get(is_p1);
            auto receiver = get(!is_p1);
            auto source = is_p1 ? started->p1 : started->p2;
            auto target = is_p1 ? started->p2 : started->p1;
            int age = state_log.back()->frame_count - started->frame_count;
            if (age < 0 || age > HeatWaitFrames || attacker->char_id != source->char_id ||
                receiver->char_id != target->char_id ||
                (receiver->move_id != target->move_id && receiver->move_id != heat_recovery_id(target))) {
                pending_heat.erase(heat);
                return;
            }
            int advantage = attacker->published_frame_advantage;
            // Each player's animation IDs belong to their own moveset; a run
            // variant must not require the opponent to use the same variant.
            bool run_pair = is_heat_run(attacker->move_id) && receiver->move_id == heat_recovery_id(target);
            if (!run_pair ||
                advantage == 0 ||
                advantage != receiver->frames_til_next_move - attacker->frames_til_next_move ||
                static_cast<int64_t>(advantage) != -static_cast<int64_t>(receiver->published_frame_advantage)) {
                return;
            }
            entry = heat->second.entry;
            entry.fa = (advantage > 0 ? "+" : "") + std::to_string(advantage);
            pending_heat.erase(heat);
            resolved_heat = true;
        }
        else if (previous && target_before && get(!is_p1, 2) &&
            previous->startup > 0 && previous->raw_move_timer >= previous->startup &&
            previous->raw_move_timer < previous->recovery &&
            attacker_now->move_id == previous->move_id &&
            receiver_now->raw_move_timer == 1 && receiver_now->hit_outcome != MoveInfoEnums::HitOutcome::NONE &&
            (receiver_now->move_id != target_before->move_id || target_before->raw_move_timer > 1) &&
            ((previous->raw_move_timer > previous->startup &&
              target_before->damage_taken > get(!is_p1, 2)->damage_taken) ||
             (target_before->simple_state == MoveInfoEnums::SimpleMoveStates::OFF_AXIS_GETUP &&
              receiver_now->complex_state == MoveInfoEnums::ComplexMoveStates::BLOCK))) {
            // Later active frames and multi-hit attacks may never cross startup
            // again. The damage tick followed by a fresh reaction is the contact.
            pending.erase(is_p1);
            pending_source.erase(is_p1);
            pending_whiff_estimate.erase(is_p1);
            entry = build(is_p1, previous);
        }
        else if (pending_count > 0) {
            auto receiver = get(!is_p1, 0);
            auto waiting = pending_source.find(is_p1);
            if (waiting != pending_source.end() && waiting->second &&
                waiting->second->move_id == attacker_now->move_id &&
                waiting->second->char_id == attacker_now->char_id &&
                !waiting->second->forced.targets.empty() &&
                attacker_now->raw_move_timer >= waiting->second->raw_move_timer &&
                attacker_now->raw_move_timer <= waiting->second->forced.frame) return;
            if (receiver != nullptr &&
                (receiver->complex_state == MoveInfoEnums::ComplexMoveStates::BLOCK || pending_count == 1)) {
                pending.erase(is_p1);
                entry = build(is_p1, pending_source[is_p1]);
                if (auto whiff = pending_whiff_estimate.find(is_p1); whiff != pending_whiff_estimate.end()) {
                    if (!entry.contact) entry = whiff->second;
                    pending_whiff_estimate.erase(whiff);
                }
                pending_source.erase(is_p1);
            }
            else {
                pending[is_p1] = pending_count - 1;
                return;
            }
        }
        else if (is_starting_attack(is_p1)) {
            auto source = get(is_p1, 1);
            if (source && target_before && receiver_now->move_id == target_before->move_id &&
                receiver_now->raw_move_timer > 1 && receiver_now->damage_taken > target_before->damage_taken &&
                receiver_now->hit_outcome != MoveInfoEnums::HitOutcome::NONE &&
                attacker_now->move_id == source->move_id && attacker_now->raw_move_timer > attacker_now->startup) {
                // Damage landed on an already recovering defender. Wait one
                // tick for the new reaction instead of displaying the old one.
                pending[is_p1] = 1;
                pending_source[is_p1] = source;
                return;
            }
            if (source && (source->attack_exit_frame || source->attack_routes.ends_in_ground_recovery) && attacker_now->move_id == source->move_id &&
                receiver_now->hit_outcome == MoveInfoEnums::HitOutcome::NONE) {
                // A later active frame can meet guard after the nominal startup.
                pending_whiff_estimate[is_p1] = build(is_p1, source);
                // On the last active tick the block outcome can precede
                // the defender's actual block animation by one more frame.
                pending[is_p1] = source->attack_routes.ends_in_ground_recovery ? 5 : 3;
                pending_source[is_p1] = source;
                return;
            }
            if (source && !source->forced.targets.empty() && attacker_now->move_id == source->move_id &&
                attacker_now->raw_move_timer <= source->forced.frame &&
                (attacker_now->raw_move_timer == source->forced.frame ||
                 source->forced.frame <= attacker_now->startup + 2)) {
                // Contact can precede the fork. Wait through its active frames
                // even on block, when the normal pending path would emit early.
                pending[is_p1] = 1;
                pending_source[is_p1] = source;
                return;
            }
            if (source && source->attack_type == MoveInfoEnums::AttackType::SMID) {
                pending_projectile[is_p1] = { state_log.back(), source };
                return;
            }
            auto receiver = get(!is_p1, 0);
            // A late active-frame hit can apply damage while the defender is
            // still ticking their idle animation. Its recovery is not hitstun.
            if (target_before && receiver->move_id == target_before->move_id &&
                (receiver->move_id == static_cast<int>(MoveInfoEnums::UniversalMoves::STANDING) ||
                 receiver->move_id == static_cast<int>(MoveInfoEnums::UniversalMoves::CROUCHING)) &&
                target_before->hit_outcome == MoveInfoEnums::HitOutcome::NONE &&
                (receiver->hit_outcome == MoveInfoEnums::HitOutcome::NORMAL_HIT_STANDING ||
                 receiver->hit_outcome == MoveInfoEnums::HitOutcome::NORMAL_HIT_CROUCHING ||
                 receiver->hit_outcome == MoveInfoEnums::HitOutcome::COUNTER_HIT_STANDING ||
                 receiver->hit_outcome == MoveInfoEnums::HitOutcome::COUNTER_HIT_CROUCHING) &&
                receiver->damage_taken > target_before->damage_taken) {
                pending[is_p1] = 1;
                pending_source[is_p1] = source;
                return;
            }
            if (is_block_transition(receiver)) {
                // the first blocked frame can still be a walk/guard state;
                // wait for the actual block reaction so fa is measured on it
                pending[is_p1] = 2;
                return;
            }
            if (receiver != nullptr &&
                (receiver->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_STANDING ||
                    receiver->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_CROUCHING)) {
                auto previous_attacker = get(is_p1, 1);
                auto current_attacker = get(is_p1, 0);
                if (previous_attacker != nullptr && current_attacker != nullptr &&
                    current_attacker->move_id == previous_attacker->move_id) {
                    // give the attacker one frame to enter its recovery
                    // animation (some moves switch to it a frame after the block)
                    pending[is_p1] = 1;
                    return;
                }
            }
            entry = build(is_p1);
        }
        else {
            auto throw_break_string = get_throw_break(is_p1);
            if (throw_break_string.length() != 0) {
                entry.move_id = throw_break_string;
            }
            else
            {
                return;
            }
        }

        auto receiver = get(!is_p1);
        // Even a ring-only or deferred contact supersedes the older visual.
        if (entry.contact) note_contact(is_p1, state_log.back()->frame_count);
        // Practice can deliberately blank both panels during a transition.
        // Register the impact now; its first signed publication owns the number.
        if (entry.contact && attacker_now->native_fa && receiver->native_fa &&
            entry.hit_type != "THROW" && !entry.forced_continuation) {
            display_contact(is_p1, entry, state_log.back(), attacker_now->startup > 0, false, std::nullopt, true);
            return;
        }
        // These contacts can enter a paired attack throw or carry their
        // timer into a stance. Resolve the observed route before publishing.
        const auto& routes = attacker_now->attack_routes;
        bool guard = receiver->complex_state == MoveInfoEnums::ComplexMoveStates::BLOCK;
        bool terminal = routes.terminal_recovery;
        bool carry = !guard && routes.paired_hit.target < 0 && routes.automatic.target >= 0 &&
            (receiver->recovery_exit.destination == cancel_format::FaceDownLandingAlias ||
             attacker_now->recovery < attacker_now->startup);
        bool gain = !guard && routes.gain.target >= 0;
        auto route = gain ? routes.gain : guard || terminal || carry ? routes.automatic : routes.paired_hit;
        if (entry.contact && !entry.fa.empty() && route.target >= 0 &&
            attacker_now->raw_move_timer >= attacker_now->startup &&
            attacker_now->raw_move_timer <= route.frame &&
            (terminal || !guard || (target_before && target_before->complex_state == MoveInfoEnums::ComplexMoveStates::BLOCK))) {
            deferred_fa[is_p1] = {{state_log.back(), entry}, gain ? WaitFor::Route : terminal ? WaitFor::TerminalRoute :
                carry ? WaitFor::CarryRoute : guard ? WaitFor::GuardRoute : WaitFor::PairedHit,
                attacker_now->move_id, receiver->move_id, route.frame, true};
            recent_entries.erase(is_p1);
            recent_publications.erase(is_p1);
            const auto& cam = state_log.back()->camera;
            deferred_fa.at(is_p1).ring_id = start_visual(is_p1, state_log.back()->frame_count, "", cam && entry.flying_origin ? cam->project(*entry.flying_origin) : std::nullopt,
                entry.hit_type, entry.flying_origin);
            return;
        }
        if (entry.forced_continuation) {
            recent_entries.erase(is_p1);
            recent_publications.erase(is_p1);
            if (entry.contact) {
                const auto& camera = state_log.back()->camera;
                const auto anchor = entry.flying_origin && camera ? camera->project(*entry.flying_origin) : std::nullopt;
                start_visual(is_p1, state_log.back()->frame_count, "", anchor, entry.hit_type, entry.flying_origin);
            }
            return;
        }
        if (!resolved_heat && is_heat_reaction(receiver)) {
            // Earlier string hits must not consume the Heat publication and
            // revise their labels as well as the pending engager label.
            recent_publications.erase(is_p1);
            recent_entries.erase(is_p1);
            pending_heat[is_p1] = { state_log.back(), entry };
            return;
        }
        auto current = get(is_p1);
        if (get(is_p1, 1) && current->raw_move_timer == 1 &&
            !get_action_frame(current) && find_stance_attack(is_p1, current, 0)) {
            pending[is_p1] = 1;
            pending_source[is_p1] = get(is_p1, 1);
            return;
        }

        if (!entry.fa.empty()) {
            using Outcome = MoveInfoEnums::HitOutcome;
            bool hit = receiver->hit_outcome == Outcome::NORMAL_HIT_STANDING ||
                       receiver->hit_outcome == Outcome::NORMAL_HIT_CROUCHING;
            bool delayed_hit = current->contact_handoff.delayed_hit && hit;
            if (hit && receiver->wall_reaction.target >= 0 && current->startup > 0 &&
                receiver->raw_move_timer <= receiver->wall_reaction.end) {
                recent_entries.erase(is_p1);
                recent_publications.erase(is_p1);
                pending_wall[is_p1] = {state_log.back(), entry};
                return;
            }
            if (current->contact_handoff.target >= 0 && current->raw_move_timer <= current->contact_handoff.frame &&
                (delayed_hit || (!current->contact_handoff.delayed_hit &&
                 current->contact_handoff.frame - current->raw_move_timer <= 2 &&
                 (receiver->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_STANDING ||
                 receiver->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_CROUCHING ||
                 receiver->hit_outcome == MoveInfoEnums::HitOutcome::COUNTER_HIT_STANDING ||
                 receiver->hit_outcome == MoveInfoEnums::HitOutcome::COUNTER_HIT_CROUCHING ||
                 (current->contact_handoff.buffered_target >= 0 && hit))))) {
                // This contact owns the next publication, even while its
                // label is held. Do not revise the preceding string hit.
                recent_entries.erase(is_p1);
                recent_publications.erase(is_p1);
                pending_contact_publication[is_p1] = {state_log.back(), entry};
                return;
            }
            int ticks = current->handoff.frame + 1 - current->raw_move_timer;
            if (entry.contact && current->startup > 0 && current->raw_move_timer > 1 &&
                current->handoff.target >= 0 && ticks >= 1 &&
                ticks <= (current->handoff.resets_at_recovery ? ContactWaitFrames : HandoffWaitFrames) &&
                !pending_handoff.contains(is_p1)) {
                pending_handoff[is_p1] = {state_log.back(), entry};
                return;
            }
            bool from_strike = current->startup > 0 || (previous && previous->startup > 0 &&
                previous->raw_move_timer == previous->startup && previous->move_id != current->move_id &&
                current->raw_move_timer == previous->raw_move_timer + 1);
            display_contact(is_p1, entry, state_log.back(), from_strike);
        }

        try {
            console::p1 = get(true, 0);
            console::p2 = get(false, 0);
        }
        catch (...) {
            console::AddLogError("exception");
        }
    }

    void resolve_deferred_fa(bool side) {
        auto it = deferred_fa.find(side);
        if (it == deferred_fa.end()) return;
        auto& wait = it->second;
        const auto start = wait.contact.started;
        auto a = get(side), d = get(!side);
        auto source = side ? start->p1 : start->p2;
        auto target = side ? start->p2 : start->p1;
        int frame = state_log.back()->frame_count, age = frame - start->frame_count;
        if (age <= 0 || age > PublicationFrames || source->char_id != a->char_id || target->char_id != d->char_id) {
            deferred_fa.erase(it);
            return;
        }
        std::optional<int> value;
        bool same_a = a->move_id == wait.attacker_id, same_d = d->move_id == wait.receiver_id;
        switch (wait.phase) {
        case WaitFor::PairedRedirect:
            // A confirmed pair consumes this entry before deferred processing.
            // If it did not occur on the following tick, release the contact.
            break;
        case WaitFor::CarryRoute:
            if (same_d && same_a && a->raw_move_timer <= wait.boundary) return;
            if (same_d && a->move_id == source->attack_routes.automatic.target && !a->startup &&
                a->raw_move_timer == wait.boundary + 1)
                value = d->frames_til_next_move - a->frames_til_next_move;
            break;
        case WaitFor::TerminalRoute:
            if (same_d && !wait.reaction_end)
                wait.reaction_end = frame + d->frames_til_next_move + d->recovery_exit.landing_tick;
            if (same_a && a->raw_move_timer <= wait.boundary + 1) return;
            if (a->move_id == source->attack_routes.automatic.target && !a->startup &&
                a->raw_move_timer == 1 && a->recovery_exit.destination >= cancel_format::FirstAlias) {
                if (same_d) value = d->frames_til_next_move + d->recovery_exit.landing_tick - a->frames_til_next_move;
                else if (wait.reaction_end) value = *wait.reaction_end - frame - a->frames_til_next_move;
            } else if (a->startup) { deferred_fa.erase(it); return; }
            break;
        case WaitFor::PairedHit:
            if (same_a && same_d && a->raw_move_timer <= wait.boundary) return;
            if ((a->move_id == source->attack_routes.paired_hit.target ||
                 a->move_id == source->attack_routes.paired_hit.buffered_target) && !same_d &&
                !a->startup && !d->startup && a->raw_move_timer == 1 && d->raw_move_timer == 1)
                value = d->frames_til_next_move - a->frames_til_next_move;
            break;
        case WaitFor::GuardRoute:
            if (same_d && same_a && a->raw_move_timer <= wait.boundary) return;
            if (same_d && a->move_id == source->attack_routes.direction_fork.target &&
                !a->startup && a->raw_move_timer == 1) {
                value = d->frames_til_next_move - a->frames_til_next_move;
                break;
            }
            if (same_d && a->move_id == source->attack_routes.automatic.target && !a->startup &&
                a->raw_move_timer == wait.boundary + 1) {
                wait.phase = WaitFor::ActionField;
                wait.attacker_id = a->move_id;
                return;
            }
            break;
        case WaitFor::Escape:
            if (!same_a || !same_d) { deferred_fa.erase(it); return; }
            if (d->raw_move_timer <= wait.boundary) return;
            break;
        case WaitFor::ThrowRelease:
            if (same_a && same_d && d->raw_move_timer <= d->recovery) return;
            if (!same_a || (d->move_id != target->recovery_exit.destination &&
                d->move_id != target->recovery_exit.forced_release.target) ||
                d->raw_move_timer != 1 || d->startup) { deferred_fa.erase(it); return; }
            value = d->frames_til_next_move - a->frames_til_next_move +
                (d->recovery_exit.destination == cancel_format::GroundEntryAlias &&
                 d->simple_state == MoveInfoEnums::SimpleMoveStates::GROUND_FACEUP);
            break;
        case WaitFor::LaunchFreeze:
            if (same_a && same_d && d->raw_move_timer == 1 && a->raw_move_timer == source->raw_move_timer) return;
            if (same_a && same_d)
                value = d->frames_til_next_move - a->frames_til_next_move + d->recovery_exit.landing_tick;
            break;
        case WaitFor::MountedPair:
            if (same_a && same_d && a->raw_move_timer < a->recovery) return;
            if (!same_a || !same_d) { deferred_fa.erase(it); return; }
            value = d->frames_til_next_move + d->recovery_exit.landing_tick - a->frames_til_next_move;
            break;
        case WaitFor::GroundRecovery:
            if (same_a && same_d) return;
            if (same_d && !a->startup && a->raw_move_timer == 1 && a->recovery == 1)
                value = d->frames_til_next_move;
            break;
        case WaitFor::OptionalRecovery:
            if (same_a && same_d && a->raw_move_timer <= wait.boundary) return;
            if (same_d && !a->startup && a->raw_move_timer == 1 &&
                a->move_id == source->attack_routes.direction_fork.target)
                value = d->frames_til_next_move - a->frames_til_next_move;
            break;
        case WaitFor::Route:
            if (same_a && same_d && a->raw_move_timer <= wait.boundary) return;
            if (same_d && a->move_id == source->attack_routes.hit.target && !a->startup &&
                a->raw_move_timer == wait.boundary + 1 && a->raw_move_timer > 1) {
                // Some hit-confirmed finishers keep the parent's timer.
                // Preserve ownership of this contact across that transition.
                wait.phase = WaitFor::ActionField;
                wait.attacker_id = a->move_id;
                return;
            }
            if ((a->move_id == source->attack_routes.hit.target || a->move_id == source->attack_routes.gain.target) && a->startup == 0 &&
                a->raw_move_timer == 1 && (same_d || (d->raw_move_timer == 1 && !d->startup))) {
                wait.phase = WaitFor::ActionField;
                wait.attacker_id = a->move_id;
                wait.receiver_id = d->move_id;
                return;
            }
            if (!same_a || !same_d) { deferred_fa.erase(it); return; }
            break;
        case WaitFor::ActionField:
            if (!same_a || !same_d) { deferred_fa.erase(it); return; }
            if (a->raw_move_timer < 2) return;
            value = d->frames_til_next_move + d->recovery_exit.landing_tick -
                ((a->actionable_frame > 0 && a->actionable_frame < a->recovery ?
                    a->actionable_frame : a->recovery) - a->raw_move_timer);
            break;
        case WaitFor::ImpactFreeze:
            if (!same_d) { deferred_fa.erase(it); return; }
            if (same_a && a->raw_move_timer <= source->attack_routes.dash.frame) return;
            if (a->move_id != source->attack_routes.dash.target || a->startup || a->raw_move_timer != 1 ||
                a->complex_state != MoveInfoEnums::ComplexMoveStates::SS) break;
            wait.attacker_id = a->move_id;
            wait.phase = WaitFor::Endpoints;
            return;
        case WaitFor::Endpoints:
            if ((!same_a && !wait.attack_end) || (!same_d && !wait.reaction_end)) {
                deferred_fa.erase(it);
                return;
            }
            // Count simulation frames, not animation ticks: hitstop and
            // slow motion can advance one fighter's timer without the other.
            if (!wait.attack_end && a->frames_til_next_move <= 0) wait.attack_end = frame + a->frames_til_next_move;
            if (!wait.reaction_end && d->frames_til_next_move <= 0) wait.reaction_end = frame + d->frames_til_next_move;
            if (!wait.attack_end || !wait.reaction_end) return;
            value = *wait.reaction_end - *wait.attack_end;
            break;
        }
        auto entry = wait.contact.entry;
        auto ring = wait.ring_id;
        bool strike = wait.from_strike;
        deferred_fa.erase(it);
        if (value) entry.fa = (*value > 0 ? "+" : "") + std::to_string(*value);
        display_contact(side, entry, start, strike, true, ring);
        if (value) { recent_entries.erase(side); recent_publications.erase(side); }
    }

    void display_contact(bool is_p1, Entry entry, const std::shared_ptr<GameSnapshot>& start, bool from_strike,
        bool released = false, std::optional<uint64_t> ring = std::nullopt, bool use_published = false) {
            const auto& defender = is_p1 ? start->p2 : start->p1;
            const auto& actor = is_p1 ? start->p1 : start->p2;
            const bool contact = entry.contact || entry.hit_type == "THROW";
            // On a miss the defender is already free. Some parent animations
            // carry their timer into a recovery follow-up; subtracting a
            // parent endpoint already in the past can invent positive FA.
            if (!contact && entry.fa.starts_with('+')) return;
            // Pending contact detection can trail the reaction by one tick.
            int first = start->frame_count;
            auto prior = get(!is_p1, 1);
            if (start == state_log.back() && prior && prior->move_id == defender->move_id &&
                prior->raw_move_timer == 1 && defender->raw_move_timer == 2) --first;
            auto native = contact ? contact_fa(is_p1, first) : std::nullopt;
            if (native) {
                entry.fa = (*native > 0 ? "+" : "") + std::to_string(*native);
            }
            if (use_published || native) deferred_fa.erase(is_p1);
            bool buffered_followup = false;
            if (use_published && !native) {
                entry.fa.clear();
                auto parent = get(is_p1, 1);
                // A buffered string can enter its next attack exactly as the
                // first block reaction starts. Its slot then belongs to the
                // follow-up; measure the interrupted strike at this same tick.
                if (start == state_log.back() && parent && parent->startup > 0 &&
                    parent->raw_move_timer >= parent->startup && parent->raw_move_timer < parent->recovery &&
                    actor->move_id != parent->move_id && actor->startup > 0 && actor->raw_move_timer == 1 &&
                    defender->complex_state == MoveInfoEnums::ComplexMoveStates::BLOCK &&
                    entry.move_id == std::to_string(parent->move_id)) {
                    if (defender->raw_move_timer == 1) {
                        int fa = defender->frames_til_next_move - (parent->recovery - parent->raw_move_timer - 1);
                        entry.fa = (fa > 0 ? "+" : "") + std::to_string(fa);
                        buffered_followup = true;
                    } else if (first == start->frame_count - 1 && state_log.size() >= 3) {
                        // The first reaction tick already published, but the
                        // buffered attack cleared the slot on the detection tick.
                        const auto& reaction = *state_log[state_log.size() - 2];
                        const auto& before = *state_log[state_log.size() - 3];
                        auto fa = native_pair(reaction, is_p1);
                        if (reaction.frame_count == first && before.frame_count == first - 1 &&
                            fa && fa != native_pair(before, is_p1)) {
                            entry.fa = (*fa > 0 ? "+" : "") + std::to_string(*fa);
                            buffered_followup = true;
                        }
                    }
                }
            }
            if (!use_published && !native && !released && start == state_log.back()) {
                deferred_fa.erase(is_p1);
                std::optional<WaitFor> phase;
                int boundary = 0;
                auto prev = get(is_p1, 1);
                using Outcome = MoveInfoEnums::HitOutcome;
                bool hit = defender->hit_outcome == Outcome::NORMAL_HIT_STANDING ||
                    defender->hit_outcome == Outcome::COUNTER_HIT_STANDING;
                const auto& optional = actor->attack_routes.forward_recovery.target >= 0 ?
                    actor->attack_routes.forward_recovery : actor->attack_routes.direction_fork;
                if (!actor->startup && !defender->startup && defender->recovery_exit.forced_release.target >= 0 &&
                    defender->raw_move_timer <= defender->recovery_exit.forced_release.frame &&
                    actor->raw_move_timer == defender->raw_move_timer &&
                    actor->complex_state == MoveInfoEnums::ComplexMoveStates::RECOVERING &&
                    defender->simple_state == MoveInfoEnums::SimpleMoveStates::GROUND_FACEUP)
                    phase = WaitFor::ThrowRelease;
                else if (hit && actor->startup && actor->raw_move_timer == actor->startup && prev &&
                    prev->move_id == actor->move_id && prev->raw_move_timer == actor->raw_move_timer &&
                    defender->simple_state == MoveInfoEnums::SimpleMoveStates::JUGGLED &&
                    defender->raw_move_timer == 1 && actor->attack_routes.dash.target < 0 &&
                    (defender->recovery_exit.destination == cancel_format::FaceDownLandingAlias ||
                     defender->recovery_exit.destination == cancel_format::GroundRestAlias))
                    phase = WaitFor::LaunchFreeze;
                else if (entry.contact && optional.target >= 0 && actor->raw_move_timer <= optional.frame &&
                    (hit || defender->complex_state == MoveInfoEnums::ComplexMoveStates::BLOCK)) {
                    phase = WaitFor::OptionalRecovery;
                    boundary = optional.frame;
                } else if (hit && actor->attack_routes.ends_in_ground_recovery &&
                    defender->simple_state == MoveInfoEnums::SimpleMoveStates::JUGGLED &&
                    defender->recovery_exit.destination == cancel_format::GroundAlias)
                    phase = WaitFor::GroundRecovery;
                else if (actor->recovery_exit.paired_redirect >= 0 && defender->raw_move_timer == 1 && entry.contact) {
                    phase = WaitFor::PairedRedirect;
                } else if (entry.hit_type == "THROW" && entry.move_id.find("br:") != 0) {
                    for (const auto& rule : defender->throw_rules)
                        boundary = std::max(boundary, std::max(rule.end, rule.transition));
                    if (!actor->startup && defender->recovery_exit.destination >= 0 &&
                        defender->recovery_exit.destination < cancel_format::FirstAlias &&
                        defender->recovery > 0 && defender->recovery < actor->recovery &&
                        defender->recovery + ThrowBreakWaitFrames < PublicationFrames)
                        phase = WaitFor::ThrowRelease;
                    else if (boundary && defender->raw_move_timer <= boundary) phase = WaitFor::Escape;
                } else if (hit && actor->attack_routes.hit.target >= 0 && actor->raw_move_timer >= actor->startup &&
                    actor->raw_move_timer <= actor->attack_routes.hit.frame) {
                    phase = WaitFor::Route;
                    boundary = actor->attack_routes.hit.frame;
                } else if (hit && !actor->startup && actor->neutral_attack_frame > 0 &&
                    actor->raw_move_timer <= 2 && defender->raw_move_timer == actor->raw_move_timer)
                    phase = WaitFor::ActionField;
                else if ((actor->startup > 0 || (prev && prev->startup > 0 &&
                    actor->raw_move_timer == prev->raw_move_timer + 1 && defender->hit_outcome == Outcome::SCREW)) &&
                    defender->simple_state == MoveInfoEnums::SimpleMoveStates::JUGGLED &&
                    (defender->hit_outcome == Outcome::SCREW || hit) &&
                    defender->recovery_exit.destination == cancel_format::FaceUpLandingAlias &&
                    !defender->recovery_exit.landing_tick &&
                    actor->attack_routes.dash.target < 0) phase = WaitFor::Endpoints;
                else if ((hit || defender->complex_state == MoveInfoEnums::ComplexMoveStates::BLOCK) &&
                    actor->attack_routes.dash.target >= 0 && prev && prev->move_id == actor->move_id &&
                    actor->raw_move_timer == prev->raw_move_timer && actor->raw_move_timer <= actor->attack_routes.dash.frame &&
                    defender->raw_move_timer <= 2) phase = WaitFor::ImpactFreeze;
                if (phase) {
                    deferred_fa[is_p1] = {{start, entry}, *phase, actor->move_id, defender->move_id, boundary, from_strike};
                    recent_entries.erase(is_p1);
                    recent_publications.erase(is_p1);
                    if (entry.contact) {
                        const auto& cam = start->camera;
                        deferred_fa.at(is_p1).ring_id = start_visual(is_p1, start->frame_count, "", cam && entry.flying_origin ? cam->project(*entry.flying_origin) : std::nullopt,
                            entry.hit_type, entry.flying_origin);
                    }
                    return;
                }
            }
            bool waiting = !native && start == state_log.back() && from_strike && entry.contact &&
                defender->simple_state == MoveInfoEnums::SimpleMoveStates::GROUND_FACEUP &&
                defender->recovery_exit.fork_frame >= defender->raw_move_timer &&
                defender->recovery_exit.fork_frame > 0;
            if (!waiting && trace_calculation) trace_calculation(entry.fa);
            const auto& camera = state_log.back()->camera;
            const auto anchor = entry.flying_origin && camera
                ? camera->project(*entry.flying_origin) : std::nullopt;
            auto open = flights.find(is_p1);
            const auto closed = last_finished_flight.find(is_p1);
            if ((closed == last_finished_flight.end() || start->frame_count > closed->second) &&
                (open == flights.end() || start->frame_count >= open->second.contact->frame_count)) {
                if (open != flights.end() && open->second.contact != start) finish_flight(is_p1);
                auto existing = flights.find(is_p1);
                const auto value = waiting ? std::string{} : entry.fa;
                uint64_t id;
                if (existing != flights.end()) {
                    id = existing->second.text_id;
                    if (existing->second.entry.fa != value) id = update_visual(is_p1, id, value);
                } else if (ring) {
                    id = *ring;
                    id = update_visual(is_p1, id, value);
                } else {
                    id = start_visual(is_p1, start->frame_count, value, anchor, !released && entry.contact ? entry.hit_type : "", entry.flying_origin);
                }
                flights[is_p1] = {start, entry, id};
                if (waiting) flights[is_p1].entry.fa.clear();
            }
            recent_entries[is_p1] = { start, entry };
            if (buffered_followup) native_contact.reset();
            else if (contact) {
                native_contact = recent_entries[is_p1];
                native_side = is_p1;
            }
            finished_attacks.erase(is_p1);
            if (use_published || native) {
                recent_entries.erase(is_p1);
                recent_publications.erase(is_p1);
                return;
            }
            recent_publications[is_p1] = { recent_entries[is_p1], get(is_p1), from_strike };
            if (waiting) {
                recent_publications[is_p1].displayed.entry.fa.clear();
                recent_entries.erase(is_p1);
            }
    }

    static bool is_heat_reaction(const std::shared_ptr<PlayerSnapshot>& player) {
        // Ordinary launch reactions can share a Heat animation index. They
        // have no run-in and must retain the strike's contact publication.
        if (player->simple_state == MoveInfoEnums::SimpleMoveStates::JUGGLED &&
            (player->recovery_exit.destination == cancel_format::FaceUpLandingAlias ||
             player->recovery_exit.destination == cancel_format::GroundEntryAlias)) return false;
        // A blocked Heat Dash can use the same reaction ID as a Heat Engager
        // hit in a different moveset. No engager run-in follows a block.
        if (player->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_STANDING ||
            player->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_CROUCHING) return false;
        using Moves = MoveInfoEnums::UniversalMoves;
        int move_id = player->move_id;
        // These reaction paths are shared (verified against Lars and Jin).
        // Do not gate them on the defender's character ID.
        return move_id == static_cast<int>(Moves::HEAT_ENGAGER_REACTION) ||
            move_id == static_cast<int>(Moves::HEAT_ENGAGER_REACTION_ALT) ||
            move_id == static_cast<int>(Moves::HEAT_ENGAGER_REACTION_SHORT) ||
            move_id == static_cast<int>(Moves::HEAT_ENGAGER_REACTION_SHORT_ALT) ||
            move_id == static_cast<int>(Moves::HEAT_ENGAGER_REACTION_LONG);
    }

    static int heat_recovery_id(const std::shared_ptr<PlayerSnapshot>& reaction) {
        // 378/379 retain their animation through recovery; the other paths
        // advance to the adjacent recovery animation (377 -> 378 included).
        if (reaction->move_id == static_cast<int>(MoveInfoEnums::UniversalMoves::HEAT_ENGAGER_REACTION_SHORT) ||
            reaction->move_id == static_cast<int>(MoveInfoEnums::UniversalMoves::HEAT_ENGAGER_REACTION_SHORT_ALT)) {
            return reaction->move_id;
        }
        return reaction->move_id + 1;
    }

    static bool is_heat_run(int move_id) {
        using Moves = MoveInfoEnums::UniversalMoves;
        return move_id == static_cast<int>(Moves::HEAT_ENGAGER_RUN) ||
            move_id == static_cast<int>(Moves::HEAT_ENGAGER_RUN_ALT) ||
            move_id == static_cast<int>(Moves::HEAT_ENGAGER_RUN_ALT2);
    }

    Entry build(bool is_p1, std::shared_ptr<PlayerSnapshot> source = nullptr) {
        Entry entry;
        auto previous = get(is_p1, 1);
        auto current = get(is_p1, 0);
        auto attacker = select_attacker(previous, current);
        auto receiver = get(!is_p1, 0);
        auto identity = source ? source : ((previous != nullptr) ? previous : current);

        entry.char_id = int(identity->char_id);
        entry.char_name = MoveInfoEnums::SafeEnum<MoveInfoEnums::CharacterCodes>::to_string(identity->char_id);
        entry.is_player = is_p1;
        entry.forced_continuation = current->char_id == identity->char_id && current->startup > 0 &&
            current->raw_move_timer > identity->forced.frame && current->raw_move_timer <= current->startup &&
            std::find(identity->forced.targets.begin(), identity->forced.targets.end(), current->move_id) !=
                identity->forced.targets.end();
        entry.move_id = std::to_string(identity->move_id);
        entry.fa = get_fa(is_p1, attacker, receiver, attacker == current);
        entry.complex_state = MoveInfoEnums::SafeEnum<MoveInfoEnums::ComplexMoveStates>::to_string(receiver->complex_state);
        entry.hit_type = MoveInfoEnums::SafeEnum<MoveInfoEnums::AttackType>::to_string(identity->attack_type);
        entry.flying_origin = get_flying_origin(is_p1, source);
        entry.contact = receiver->hit_outcome != MoveInfoEnums::HitOutcome::NONE;

        return entry;
    }

    std::optional<WorldPoint> get_flying_origin(bool is_p1,
        const std::shared_ptr<PlayerSnapshot>& source = nullptr) const {
        if (state_log.empty()) return std::nullopt;
        const int now = state_log.back()->frame_count;
        int first_frame = now - 4;
        // Delayed projectile publications still belong to their original
        // attack. Heat entries already preserve the origin in their Entry.
        if (source) {
            for (auto it = state_log.rbegin(); it != state_log.rend(); ++it) {
                if (now - (*it)->frame_count > ProjectileWaitFrames) break;
                if ((is_p1 ? (*it)->p1 : (*it)->p2) == source) {
                    first_frame = (*it)->frame_count;
                    break;
                }
            }
        }
        for (size_t i = state_log.size(); i-- > 1;) {
            if (state_log[i]->frame_count < first_frame) break;
            const auto& receiver = is_p1 ? state_log[i]->p2 : state_log[i]->p1;
            const auto& previous = is_p1 ? state_log[i - 1]->p2 : state_log[i - 1]->p1;
            if (!receiver->contact_position || receiver->char_id != previous->char_id ||
                receiver->hit_outcome == MoveInfoEnums::HitOutcome::NONE) continue;
            const bool fresh = previous->hit_outcome == MoveInfoEnums::HitOutcome::NONE ||
                receiver->contact_position != previous->contact_position ||
                receiver->damage_taken != previous->damage_taken ||
                receiver->raw_move_timer < previous->raw_move_timer;
            if (fresh) return receiver->contact_position;
        }
        // The first hitbox vector is updated into the active pose one frame
        // after the startup boundary. Look only at this attack's active window;
        // idle/recovery frames retain stale vectors from the preceding move.
        for (auto it = state_log.rbegin(); it != state_log.rend(); ++it) {
            if (now - (*it)->frame_count > 4) break;
            const auto& attacker = is_p1 ? (*it)->p1 : (*it)->p2;
            if (attacker->startup > 0 && attacker->raw_move_timer >= attacker->startup &&
                attacker->raw_move_timer <= attacker->startup + 2 && attacker->attack_hitbox_position) {
                return attacker->attack_hitbox_position;
            }
        }
        return std::nullopt;
    }

    static std::shared_ptr<PlayerSnapshot> select_attacker(
        const std::shared_ptr<PlayerSnapshot>& previous,
        const std::shared_ptr<PlayerSnapshot>& current) {
        // the entry is created a frame or two after the impact. by then the
        // attacker may have moved on to a separate recovery/recoil animation
        // (startup == 0), which is the state that actually determines how soon
        // they can act again. use it, but never use a state that belongs to a
        // newly started move.
        if (current == nullptr) {
            return previous;
        }
        if (previous == nullptr) {
            return current;
        }
        if (current->move_id == previous->move_id) {
            return current;
        }
        bool is_recovery =
            current->startup == 0 &&
            current->move_id != static_cast<int>(MoveInfoEnums::UniversalMoves::STANDING) &&
            current->move_id != static_cast<int>(MoveInfoEnums::UniversalMoves::CROUCHING) &&
            current->hit_outcome == MoveInfoEnums::HitOutcome::NONE &&
            current->stun_state == MoveInfoEnums::StunStates::NONE;
        return is_recovery ? current : previous;
    }

    static bool is_block_transition(const std::shared_ptr<PlayerSnapshot>& receiver) {
        if (receiver == nullptr) {
            return false;
        }
        return (receiver->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_STANDING ||
                receiver->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_CROUCHING) &&
            receiver->complex_state != MoveInfoEnums::ComplexMoveStates::BLOCK;
    }

    static bool uses_attack_exit(const std::shared_ptr<PlayerSnapshot>& attacker,
        const std::shared_ptr<PlayerSnapshot>& receiver) {
        using Outcome = MoveInfoEnums::HitOutcome;
        auto outcome = receiver->hit_outcome;
        return attacker->attack_exit_frame > 0 && attacker->attack_exit_frame > attacker->raw_move_timer &&
            (outcome == Outcome::BLOCKED_STANDING || outcome == Outcome::BLOCKED_CROUCHING ||
             outcome == Outcome::NORMAL_HIT_STANDING || outcome == Outcome::NORMAL_HIT_CROUCHING ||
             outcome == Outcome::COUNTER_HIT_STANDING || outcome == Outcome::COUNTER_HIT_CROUCHING);
    }

    std::string get_fa(bool is_p1,
        std::shared_ptr<PlayerSnapshot> attacker,
        std::shared_ptr<PlayerSnapshot> receiver,
        bool use_raw_receiver = true) {
        // A blocked attack may recoil into a new animation with its own
        // recovery. A fresh signed pair matching both live timers is more
        // reliable than inferring an actionable frame from the parent.
        if (use_raw_receiver && attacker->startup == 0 &&
            (receiver->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_STANDING ||
             receiver->hit_outcome == MoveInfoEnums::HitOutcome::BLOCKED_CROUCHING)) {
            auto previous = get(is_p1, 1);
            int raw = receiver->frames_til_next_move - attacker->frames_til_next_move;
            if (previous && attacker->published_frame_advantage != previous->published_frame_advantage &&
                attacker->published_frame_advantage == raw &&
                int64_t(receiver->published_frame_advantage) == -int64_t(raw))
                return (raw > 0 ? "+" : "") + std::to_string(raw);
        }
        if (attacker->attack_type == MoveInfoEnums::AttackType::THROW) {
            // Connected throw animations lock both sides even with outcome NONE.
            auto& exit = receiver->recovery_exit;
            int advantage = (exit.compulsory_exit_frame > receiver->raw_move_timer ?
                exit.compulsory_exit_frame - receiver->raw_move_timer : receiver->frames_til_next_move) -
                attacker->frames_til_next_move +
                (!exit.compulsory_exit_frame && exit.landing_tick &&
                 (receiver->simple_state == MoveInfoEnums::SimpleMoveStates::GROUND_FACEUP ||
                  receiver->simple_state == MoveInfoEnums::SimpleMoveStates::GROUND_FACEDOWN ||
                  receiver->simple_state == MoveInfoEnums::SimpleMoveStates::KNOCKDOWN));
            return (advantage > 0 ? "+" : "") + std::to_string(advantage);
        }
        if (receiver->simple_state == MoveInfoEnums::SimpleMoveStates::KNOCKDOWN) {
            if (use_raw_receiver && receiver->recovery_exit.knockdown_endpoint &&
                attacker->startup > 0 && receiver->frames_til_next_move > 0 &&
                receiver->hit_outcome != MoveInfoEnums::HitOutcome::NONE) {
                int value = receiver->frames_til_next_move - attacker->frames_til_next_move +
                    (receiver->recovery_exit.destination == cancel_format::GroundRollAlias);
                return (value > 0 ? "+" : "") + std::to_string(value);
            }
            if (use_raw_receiver && receiver->ground_endpoint && receiver->frames_til_next_move > 0 &&
                attacker->startup > 0 && attacker->frames_til_next_move > 0 &&
                (receiver->hit_outcome == MoveInfoEnums::HitOutcome::NORMAL_HIT_STANDING ||
                 receiver->hit_outcome == MoveInfoEnums::HitOutcome::NORMAL_HIT_CROUCHING)) {
                // Only use the numeric endpoint for a confirmed automatic
                // finisher, not for arbitrary knockdowns or wake-up options.
                for (int i = 1; i <= StanceSearchFrames; ++i) {
                    auto parent = get(is_p1, i);
                    if (!parent || parent->char_id != attacker->char_id ||
                        parent->raw_move_timer != attacker->raw_move_timer - i) break;
                    if (parent->move_id == attacker->move_id) continue;
                    if (parent->contact_handoff.forced_route && parent->contact_handoff.target == attacker->move_id &&
                        parent->raw_move_timer == parent->contact_handoff.frame) {
                        int value = receiver->frames_til_next_move - attacker->frames_til_next_move;
                        return (value > 0 ? "+" : "") + std::to_string(value);
                    }
                    break;
                }
            }
            return "KND";
        }
        else if (receiver->hit_outcome == MoveInfoEnums::HitOutcome::JUGGLE) {
            return "JGL";
        }
        else {
            int frames_ago = use_raw_receiver ? 0 : 1;
            auto stance = stance_block_remaining(is_p1, attacker, receiver, frames_ago);
            int time_till_recovery_p1 = stance ? *stance : get_frames_til_next_move(is_p1, attacker, frames_ago);
            if (uses_attack_exit(attacker, receiver))
                time_till_recovery_p1 = attacker->attack_exit_frame - attacker->raw_move_timer;
            int time_till_recovery_p2;
            if (receiver->hit_outcome == MoveInfoEnums::HitOutcome::NONE) {
                time_till_recovery_p2 = 0;
            }
            else if (use_raw_receiver) {
                const int early = receiver->recovery_exit.compulsory_exit_frame;
                time_till_recovery_p2 = early > receiver->raw_move_timer ? early - receiver->raw_move_timer :
                    receiver->frames_til_next_move + receiver->recovery_exit.landing_tick;
            }
            else {
                // the entry was created after the attacker had already moved
                // on; fall back to the old convention for the first reaction frame
                time_till_recovery_p2 = receiver->recovery - receiver->move_timer;
            }

            int raw_fa = time_till_recovery_p2 - time_till_recovery_p1;
            std::string raw_fa_str = std::to_string(raw_fa);

            if (raw_fa > 0) {
                raw_fa_str = "+" + raw_fa_str;
            }
            return raw_fa_str;
        }
    }
    

    void track_action_frame(bool is_p1, const std::shared_ptr<PlayerSnapshot>& player) {
        MoveKey key{ static_cast<int>(player->char_id), player->move_id };
        auto previous = last_action_field.find(is_p1);
        bool published = previous != last_action_field.end() &&
            previous->second.first.first == key.first &&
            previous->second.second != player->actionable_frame;
        last_action_field[is_p1] = { key, player->actionable_frame };
        // A change on the very first stance frame is a publication too (Lars).
        if (published && player->actionable_frame > 0 && player->actionable_frame < player->recovery) {
            action_frames[key] = player->actionable_frame;
        }
    }

    std::optional<int> get_action_frame(const std::shared_ptr<PlayerSnapshot>& player) const {
        auto found = action_frames.find({ static_cast<int>(player->char_id), player->move_id });
        if (found != action_frames.end() && found->second > 0 && found->second < player->recovery) {
            return found->second;
        }
        return std::nullopt;
    }

    std::optional<std::pair<std::shared_ptr<PlayerSnapshot>, int>> find_stance_attack(
        bool is_p1, const std::shared_ptr<PlayerSnapshot>& attacker, int frames_ago,
        bool metadata_endpoint = false) {
        if (attacker->startup != 0 || attacker->hit_outcome != MoveInfoEnums::HitOutcome::NONE ||
            attacker->stun_state != MoveInfoEnums::StunStates::NONE) {
            return std::nullopt;
        }
        for (int extra = 1; extra <= StanceSearchFrames; ++extra) {
            int elapsed = frames_ago + extra;
            auto attack = get(is_p1, elapsed);
            if (!attack) return std::nullopt;
            if (attack->move_id == attacker->move_id || attack->startup == 0) continue;
            if ((!metadata_endpoint && attacker->recovery <= attack->recovery) ||
                attacker->raw_move_timer > elapsed) {
                return std::nullopt;
            }
            return std::make_pair(attack, elapsed);
        }
        return std::nullopt;
    }

    std::optional<int> stance_block_remaining(bool is_p1,
        const std::shared_ptr<PlayerSnapshot>& attacker,
        const std::shared_ptr<PlayerSnapshot>& receiver, int frames_ago) {
        if (attacker->simple_state == MoveInfoEnums::SimpleMoveStates::AIRBORNE ||
            attacker->neutral_attack_frame <= 0 || attacker->neutral_attack_frame >= attacker->recovery ||
            (receiver->hit_outcome != MoveInfoEnums::HitOutcome::BLOCKED_STANDING &&
             receiver->hit_outcome != MoveInfoEnums::HitOutcome::BLOCKED_CROUCHING)) return std::nullopt;
        if (!find_stance_attack(is_p1, attacker, frames_ago, true)) return std::nullopt;
        return attacker->neutral_attack_frame - attacker->raw_move_timer;
    }

    int get_frames_til_next_move(bool is_p1, const std::shared_ptr<PlayerSnapshot>& attacker, int frames_ago) {
        if (auto action = get_action_frame(attacker)) {
            return *action - attacker->raw_move_timer;
        }
        // A fresh airborne recovery runs to its own landing boundary. Optional
        // aerial follow-ups are not a return to neutral or a standing stance.
        if (!attacker->startup && attacker->simple_state == MoveInfoEnums::SimpleMoveStates::AIRBORNE)
            return attacker->frames_til_next_move;
        if (auto stance = find_stance_attack(is_p1, attacker, frames_ago)) {
            return stance->first->frames_til_next_move - stance->second -
                (attacker->recovery - stance->first->recovery);
        }
        return attacker->frames_til_next_move;
    }

    bool is_starting_attack(bool is_p1) {
        int before = 2;
        auto player = get(is_p1, before);
        if (player != nullptr && player->startup != 0) {
            int cur_frame_count = state_log.back()->frame_count;
            int prev_frame_count = state_log[state_log.size() - 2]->frame_count;
            int dropped_frames = cur_frame_count - prev_frame_count - 1;
            int diff = player->startup - player->move_timer - 1;
            if (diff >= 0 && diff <= dropped_frames) {
                auto previous_player = get(is_p1, before + 1);
                if (previous_player != nullptr && previous_player->move_timer < player->move_timer) {
                    return true;
                }
            }
        }
        return false;
    }

    std::string get_throw_break(bool is_p1) {
        auto state = get(!is_p1);
        auto throw_tech = state->throw_tech;
        if (throw_tech == MoveInfoEnums::ThrowTechs::NONE ||
            throw_tech == MoveInfoEnums::ThrowTechs::BROKEN_ThrowTechs) {
            return "";
        }

        auto prev_state = get(is_p1, 2);
        if (prev_state == nullptr) {
            return "";
        }
        int move_id = prev_state->move_id;
        std::string current_buttons = MoveInfoEnums::SafeEnum<MoveInfoEnums::InputAttackCodes>::to_string(get(!is_p1, 1)->input_button);
        if (current_buttons.find('1') == std::string::npos &&
            current_buttons.find('2') == std::string::npos) {
            if (move_id != get(is_p1, 1)->move_id) {
                return "br: " + MoveInfoEnums::SafeEnum<MoveInfoEnums::ThrowTechs>::to_string(throw_tech);
            }
            return "";
        }

        std::string correct = MoveInfoEnums::SafeEnum<MoveInfoEnums::ThrowTechs>::to_string(state->throw_tech);

        int i = 2;
        for (int _ = 0; _ < 1000; _++) {
            state = get(!is_p1, i);
            if (state == nullptr || move_id != get(is_p1, i)->move_id) {
                std::string relevant = current_buttons;
                // Replace operations would be implemented here
                auto throw_break = MoveInfoEnums::SafeEnum<MoveInfoEnums::InputAttackCodes>::from_string(relevant);
                std::string break_string = relevant;
                // Replace operations would be implemented here
                return break_string + "/" + correct + " " + std::to_string(i - 2);
            }
            std::string buttons = MoveInfoEnums::SafeEnum<MoveInfoEnums::InputAttackCodes>::to_string(state->input_button);
            if (buttons.find('1') != std::string::npos || buttons.find('2') != std::string::npos) {
                return "";
            }
            i++;
        }
        throw std::runtime_error("get_throw_break");
    }

    bool just_lost_health(bool is_p1) {
        auto prev_state = get(is_p1, 2);
        if (prev_state == nullptr) {
            return false;
        }
        auto next_state = get(is_p1, 1);
        return next_state->damage_taken != prev_state->damage_taken;
    }

    std::string get_interrupt(bool is_p1) {
        auto state = get(!is_p1, 1);
        if (state->move_timer != 0) {
            int d = state->startup - state->move_timer;
            if (d > 0) {
                return "c" + std::to_string(d) + " " + std::to_string(state->startup);
            }
        }
        if (state->complex_state != MoveInfoEnums::ComplexMoveStates::BLOCK) {
            for (int i = 2; i < get(is_p1)->startup; i++) {
                auto s = get(!is_p1, i);
                if (s != nullptr) {
                    if (s->complex_state == MoveInfoEnums::ComplexMoveStates::BLOCK) {
                        auto ss = get(is_p1, i - 1);
                        return "b" + std::to_string(ss->startup - ss->move_timer) + " " +
                            std::to_string(ss->startup) + " " +
                            std::to_string(state_log[state_log.size() - i]->frame_count);
                    }
                }
            }
        }
        return "";
    }
};
