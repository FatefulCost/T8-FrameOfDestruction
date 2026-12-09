#pragma once
#include "CancelFormat.h"
#include <bit>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace stance_metadata {
    using cancel_format::Cancel;
    // Direction bits observed on the three equivalent wall checks. Their
    // mapping to world axes is not needed to identify the shared target.
    inline constexpr uint32_t WallDirections = 0x0e;
    inline constexpr int WallWindowStart = 2, WallWindowLimit = 10;
    inline constexpr int ContactScanLimit = 12; // Only short contact dispatch lists are decoded.
    inline constexpr int ContactSlack = 2; // The cancel window can start this many frames after startup.
    inline constexpr int DelayedHitLimit = 30; // Maximum startup-to-handoff delay accepted on hit.
}

struct ForcedContinuation {
    int frame = 0;
    std::vector<int> targets;
};

struct AutoHandoff {
    int frame = 0, target = -1;
    bool forced_route = false;
    int buffered_target = -1;
    bool delayed_hit = false;
    bool resets_at_recovery = false; // The terminal route starts a new timer after the last parent tick.
};

struct WallReaction {
    int target = -1, end = 0;
};

// A hit-tested stance entry, or an immediate automatic continuation at
// the contact boundary. Observe the actual destination before using it.
struct AttackRoutes {
    AutoHandoff hit, dash, paired_hit, automatic, gain;
    bool terminal_recovery = false;
    bool ends_in_ground_recovery = false;
    AutoHandoff forward_recovery, direction_fork;
};

template<class Read>
AttackRoutes ReadAttackRoutes(uintptr_t move, int startup, int recovery, Read read) {
    using namespace cancel_format;
    uintptr_t list = 0;
    if (!move || startup <= 0 || !read(move + MoveListOffset, &list, sizeof(list)) || !list) return {};
    AttackRoutes routes;
    uint32_t latch_condition = 0;
    int direction_frame = -1;
    for (int i = 0; i < ListScanLimit; ++i) {
        Cancel c{};
        if (!read(list + i * sizeof(c), &c, sizeof(c))) return {};
        if (c.command == EndCommand) {
            routes.ends_in_ground_recovery = c.flags == flags::AliasExit && c.target == GroundEntryAlias &&
                c.transition == recovery;
            routes.terminal_recovery = c.flags == flags::Direct && c.transition == recovery &&
                routes.automatic.frame == recovery - 1 && c.target == routes.automatic.target;
            return routes;
        }
        // A forward latch on the last startup tick gates the subsequent
        // fixed dash route. Read the predicate and destination from the list.
        if (c.command == 0x40 && c.flags == flags::ButtonLatch && c.target == IdleAlias &&
            c.start <= startup - 1 && c.end == startup - 1 && c.transition == c.end && c.requirements)
            read(c.requirements, &latch_condition, sizeof(latch_condition));
        // A freely cancellable strike may advertise recovery before startup.
        // Its fixed no-input continuation still owns uncancelled recovery.
        bool free_cancel = recovery > 0 && recovery < startup && !c.command &&
            c.flags == flags::Automatic && c.start == c.end && c.end == c.transition;
        if (c.target >= FirstAlias || c.transition < startup || (c.transition >= recovery && !free_cancel) ||
            c.transition - startup > stance_metadata::DelayedHitLimit ||
            (c.end > c.transition && !(c.start == 1 && c.end == OpenEnd && !c.command)) ||
            (c.command ? (c.command > 0x3ff || c.flags != flags::Direct) : c.flags != flags::Automatic)) continue;
        uint32_t reqs[NextParameter + 1]{};
        if (!c.requirements || !read(c.requirements, reqs, sizeof(reqs))) continue;
        if (c.transition == c.end + 1 &&
            ((c.command == 0x40 && c.flags == flags::Direct && c.start == startup) ||
             (!c.command && latch_condition && reqs[0] == latch_condition)))
            routes.forward_recovery = {c.transition, c.target};
        if (c.command && c.start == c.end && c.end == c.transition && !reqs[0] &&
            c.flags == flags::Direct) direction_frame = c.transition;
        if (!c.command && c.start == direction_frame && c.end == c.start &&
            c.transition == c.end && !reqs[0]) routes.direction_fork = {c.transition, c.target};
        if (c.end > c.transition) {
            // Cinematic contact branch: the active strike freezes, then
            // both fighters enter new animations with fresh clocks.
            if (reqs[0] == req::CinematicRoute && c.transition == startup + 1) {
                if (routes.paired_hit.target < 0) routes.paired_hit = {c.transition,c.target};
                else if (routes.paired_hit.target != c.target) routes.paired_hit.buffered_target = c.target;
            }
            if (reqs[0] == req::HitRoute && !reqs[1] && routes.hit.target < 0)
                routes.hit = {c.transition, c.target};
            continue;
        }
        if (!c.command && reqs[0] == req::GainRoute && ((c.start == 1 && c.transition == c.end) ||
            (c.start == startup && c.end == startup + 1 && c.transition > c.end)))
            routes.gain = {c.transition, c.target};
        if (!c.command && c.start == startup && c.transition == c.end + 1 && reqs[0] == 2)
            routes.paired_hit = {c.transition, c.target};
        if (!c.command && c.start == c.transition && c.end == c.transition &&
            reqs[0] == 0 && reqs[1] == 0 && reqs[NextId] == req::End)
            routes.automatic = {c.transition, c.target};
        if (latch_condition && !c.command && reqs[0] == latch_condition &&
            c.start == c.transition && c.end == c.transition)
            routes.dash = {c.transition, c.target};
        if (routes.hit.target < 0 && ((reqs[0] == req::HitRoute && !reqs[1]) || (!c.command && !reqs[0] && !reqs[1] &&
            reqs[NextId] == req::End && c.start == c.transition && c.transition == startup + 1)))
            routes.hit = {c.transition, c.target};
    }
    return {};
}

// Default destination of the reaction if no optional cancel was selected.
// Both implicit (zero) and explicit animation-end records occur in movesets.
struct RecoveryExit {
    int destination = -1;
    bool landing_tick = false;
    int fork_frame = 0;
    int fork_target = -1;
    int compulsory_exit_frame = 0;
    bool knockdown_endpoint = false;
    int paired_button_frame = 0;
    int paired_redirect = -1;
    AutoHandoff forced_release;
    int buffered_attack_frame = 0;
};

template<class Read>
RecoveryExit ReadRecoveryExit(uintptr_t move, int recovery, Read read) {
    using namespace cancel_format;
    uintptr_t list = 0;
    if (!move || !read(move + MoveListOffset, &list, sizeof(list)) || !list) return {};
    int frame = 0, target = -1, choices = 0;
    int early_frame = 0, early_target = -1;
    int button_frame = 0, buttons = 0;
    int redirect = -1;
    AutoHandoff release;
    int buffered = 0, idle = 0;
    for (int i = 0; i < ListScanLimit; ++i) {
        Cancel c{};
        if (!read(list + i * sizeof(c), &c, sizeof(c))) break;
        if (c.command != EndCommand) {
            if ((i == 0 && c.flags == flags::Direct && c.command && c.start == 1 &&
                 c.end == OpenEnd && c.target < FirstAlias && c.transition > 1 && c.transition < recovery) ||
                (i == 1 && buffered && !c.command && c.flags == flags::AutomaticAlias &&
                 c.target == IdleAlias && c.transition == c.start && c.start == c.end && c.start > buffered)) {
                uint32_t predicate[NextParameter + 1]{};
                if (c.requirements && read(c.requirements, predicate, sizeof(predicate)) &&
                    !predicate[0] && !predicate[1] && predicate[NextId] == req::End)
                    (i == 0 ? buffered : idle) = c.transition;
            }
            if (i == 0 && !c.command && c.flags == flags::Automatic && c.target < FirstAlias &&
                c.start == c.end && c.end == c.transition && c.start > 1 && c.start < recovery && c.requirements) {
                uint32_t predicate[NextParameter + 1]{};
                if (read(c.requirements, predicate, sizeof(predicate)) && !predicate[0] &&
                    !predicate[1] && predicate[NextId] == req::End)
                    release = {c.transition, c.target};
            }
            if (i == 0 && !c.command && c.flags == flags::Automatic && c.target < FirstAlias &&
                c.start == c.transition && c.start > 0 && c.end > c.start && c.end < recovery &&
                c.requirements) {
                uint32_t req_id = 0;
                if (read(c.requirements, &req_id, sizeof(req_id)) && req_id == req::PairedRedirect)
                    redirect = c.target;
            }
            if (!c.command && c.flags == flags::AutomaticAlias &&
                c.target == FaceDownExitAlias && c.start > 0 && c.start <= c.end &&
                c.end == c.transition && c.transition < recovery && c.requirements) {
                uint32_t predicate[NextParameter + 1]{};
                if (read(c.requirements, predicate, sizeof(predicate)) && !predicate[0] &&
                    !predicate[1] && predicate[NextId] == req::End) {
                    early_frame = c.transition;
                    early_target = c.target;
                }
            }
            if (i < 2 && c.flags == flags::Direct && c.target < FirstAlias && c.start == 1 &&
                c.end == c.transition && c.transition > 1 && c.transition < recovery &&
                (!button_frame || button_frame == c.transition) && c.requirements) {
                uint32_t predicate[NextParameter + 1]{};
                if (read(c.requirements, predicate, sizeof(predicate)) && !predicate[0] && !predicate[1] &&
                    predicate[NextId] == req::End) {
                    if (c.command == NeutralButton(RightPunch)) buttons |= RightPunch;
                    if (c.command == NeutralButton(RightKick)) buttons |= RightKick;
                    button_frame = c.transition;
                }
            }
            // A group of commandless choices at the same tick can replace
            // the nominal landing recovery with a separate animation.
            if (c.command || !c.requirements || c.start < 1 || c.start >= c.end ||
                c.end != c.transition || c.transition >= recovery ||
                (c.flags != flags::Automatic && c.flags != flags::AutomaticAlias)) {
                frame = choices = 0;
                target = -1;
            } else {
                if (frame != c.transition) { frame = c.transition; choices = 0; target = -1; }
                if (c.target < FirstAlias) {
                    if (target == -1) target = c.target;
                    if (target != c.target) target = -2;
                }
                ++choices;
            }
            continue;
        }
        if ((c.transition == 0 || c.transition == recovery) &&
            (c.flags == flags::AliasExit || c.flags == flags::Direct)) {
            // An open terminal window already includes the landing in its
            // recovery. Only implicit and single-tick landings need the tick.
            bool landing = has_landing_tick(c.target) && c.start == c.transition && c.end == c.transition;
            bool ground_exit = c.target == FaceDownExitAlias || c.target == GroundRollAlias ||
                c.target == GroundRestAlias;
            return {c.target, landing, landing && choices > 1 && target >= 0 ? frame : 0, target,
                (i == 1 && c.target == early_target) ||
                    (early_target == FaceDownExitAlias && c.target == FaceDownLandingAlias && landing) ? early_frame : 0,
                c.flags == flags::AliasExit && ground_exit && (c.transition == recovery || c.target == GroundRollAlias),
                i == 2 && c.target == IdleAlias && c.transition == recovery &&
                    buttons == (RightPunch | RightKick) ? button_frame : 0,
                i == 1 && c.target == IdleAlias ? redirect : -1,
                i == 1 && c.target == GroundAlias && !c.transition ? release : AutoHandoff{},
                i == 2 && idle && c.target == IdleAlias && !c.transition ? buffered : 0};
        }
        break;
    }
    return {};
}

// Some knockdowns have only automatic, first-frame environment checks and
// an explicit grounded exit at recovery. There is no player-selected wakeup
// within that reaction. Delay the number until the check window has closed.
template<class Read>
int ReadKnockdownCheckWindow(uintptr_t move, int recovery, Read read) {
    using namespace cancel_format;
    uintptr_t list = 0;
    if (!move || !read(move + MoveListOffset, &list, sizeof(list)) || !list) return 0;
    int end = 0;
    for (int i = 0; i < stance_metadata::ContactScanLimit; ++i) {
        Cancel c{};
        if (!read(list + i * sizeof(c), &c, sizeof(c))) return 0;
        if (c.command == EndCommand)
            return c.flags == flags::AliasExit && c.target == FaceDownExitAlias &&
                c.start == recovery && c.transition == recovery ? end : 0;
        if (c.command || c.flags != flags::Automatic || c.target >= FirstAlias ||
            c.start != 1 || c.transition != 1 || c.end < 1 || c.end >= recovery ||
            !c.requirements) return 0;
        uint32_t req = 0;
        if (!read(c.requirements, &req, sizeof(req)) || !req) return 0;
        if (c.end > end) end = c.end;
    }
    return 0;
}

// The hit reaction checks three wall directions during the same window.
// Read the destination from the moveset; reaction IDs vary by character.
template<class Read>
WallReaction ReadWallReaction(uintptr_t move, Read read) {
    using namespace cancel_format;
    uintptr_t list = 0;
    if (!move || !read(move + MoveListOffset, &list, sizeof(list)) || !list) return {};
    WallReaction route;
    int mask = 0;
    using namespace stance_metadata;
    for (int i = 0; i < std::popcount(WallDirections); ++i) {
        stance_metadata::Cancel c{};
        uint32_t condition[2]{};
        if (!read(list + i * sizeof(c), &c, sizeof(c)) || c.command || c.flags != flags::Automatic ||
            c.target >= FirstAlias || c.start != WallWindowStart || c.transition != c.start ||
            c.end < WallWindowStart || c.end > WallWindowLimit ||
            (i && (route.target != c.target || route.end != c.end)) || !c.requirements ||
            !read(c.requirements, condition, sizeof(condition)) || condition[0] != req::WallDirection ||
            !std::has_single_bit(condition[1]) || !(condition[1] & WallDirections)) return {};
        mask |= condition[1];
        route = {c.target, c.end};
    }
    return mask == WallDirections ? route : WallReaction{};
}

// Two contact routes dispatch the same recovery just after the active
// window. A miss reaches the ordinary end of the move instead.
template<class Read>
AutoHandoff ReadContactHandoff(uintptr_t move, int startup, int recovery, Read read) {
    using namespace cancel_format;
    uintptr_t list = 0;
    if (!move || startup <= 0 || !read(move + MoveListOffset, &list, sizeof(list)) || !list) return {};
    AutoHandoff route;
    bool button_latch = false;
    int buffered_target = -1, buffered_frame = 0;
    int count = 0;
    using namespace stance_metadata;
    for (int i = 0; i < ContactScanLimit; ++i) {
        stance_metadata::Cancel c{};
        if (!read(list + i * sizeof(c), &c, sizeof(c))) return {};
        if (c.command == EndCommand)
            return count && c.target == IdleAlias && c.transition == recovery ? route : AutoHandoff{};
        if (!c.command && c.flags == flags::StateMarker && c.target == IdleAlias) continue;
        if (!count && (c.command >> CommandKindShift) == ButtonKind && c.start == 1) {
            if (c.flags == flags::Direct && c.end == 1 && c.transition == 1) continue;
            if (c.flags == flags::ButtonLatch && c.target == IdleAlias && c.end == c.transition &&
                c.end >= startup && c.end <= startup + ContactSlack) { button_latch = true; continue; }
        }
        if (c.command || (c.flags != flags::Automatic && c.flags != flags::ConditionalAutomatic) || c.target >= FirstAlias ||
            c.start < startup || c.start > startup + ContactSlack || c.end < c.start ||
            c.transition >= recovery || c.transition < c.end ||
            (count && route.frame != c.transition)) return {};
        uint32_t condition[2]{};
        if (!c.requirements || !read(c.requirements, condition, sizeof(condition))) return {};
        // A hit-tested recovery can be scheduled well after the active
        // window. Only predict this delay for a single commandless route.
        bool delayed = c.transition - c.end > 1;
        if (route.delayed_hit || (delayed && (count || button_latch || c.flags != flags::Automatic ||
            condition[0] != req::HitRoute || condition[1] || c.start != startup ||
            c.transition - startup > DelayedHitLimit))) return {};
        if (button_latch && condition[0] == req::BufferedButton && condition[1] == 2) {
            if (buffered_target >= 0 || count || c.flags != flags::Automatic ||
                c.start != c.transition || c.end != c.transition) return {};
            buffered_target = c.target;
            buffered_frame = c.transition;
            continue;
        }
        if ((condition[0] != 0 && condition[0] != req::ContactA && condition[0] != req::HitRoute && condition[0] != req::ContactB && condition[0] != req::ContactC) ||
            condition[1] || (count && route.target != c.target) || route.forced_route) return {};
        if (c.flags == flags::ConditionalAutomatic && !condition[0]) return {};
        bool fixed_default = !condition[0] && c.start == c.transition && count >= 1 && !button_latch;
        if (!condition[0] && !fixed_default && !button_latch) return {};
        route = {c.transition, c.target};
        route.delayed_hit = delayed;
        if (buffered_frame == c.transition && buffered_target != c.target)
            route.buffered_target = buffered_target;
        route.forced_route = fixed_default;
        ++count;
    }
    return {};
}

// A reaction with only this terminal cancel exhausts its animation before
// passing to the universal grounded state. Its recovery is a measurable end.
template<class Read>
bool ReadGroundEndpoint(uintptr_t move, Read read) {
    using namespace cancel_format;
    uintptr_t list = 0;
    stance_metadata::Cancel c{};
    return move && read(move + MoveListOffset, &list, sizeof(list)) && list && read(list, &c, sizeof(c)) &&
        c.command == EndCommand && c.flags == flags::AliasExit && c.target == GroundAlias &&
        c.start == 0 && c.transition == 0 && c.end == 0;
}

// All four neutral attacks share a buffered window inside the current move.
// Later directional exits do not postpone the first available attack.
template<class Read>
int ReadBufferedAttackWindow(uintptr_t list, int recovery, Read read) {
    using namespace cancel_format;
    int start = 0, end = 0, frame = 0, mask = 0;
    for (int i = 0; i < ListScanLimit; ++i) {
        Cancel c{};
        if (!read(list + i * sizeof(c), &c, sizeof(c))) return 0;
        if (c.command == EndCommand)
            return c.flags == flags::Direct && c.target < FirstAlias && c.transition == recovery &&
                mask == AllButtons ? frame : 0;
        if (!i) { start = c.start; end = c.end; frame = c.transition; }
        if (!c.command || c.target >= FirstAlias || c.transition != frame || c.end != end ||
            start <= 1 || start >= frame || frame >= end || end >= recovery) return 0;
        if ((c.command >> CommandKindShift) != ButtonKind) {
            if (mask != AllButtons || c.start <= frame || c.start > end ||
                (c.flags != flags::Direct && c.flags != flags::DirectionalExit)) return 0;
            continue;
        }
        if (c.start != start || (c.flags != flags::Direct && c.flags != flags::AlternateButton)) return 0;
        for (int bit : {LeftPunch, RightPunch, LeftKick, RightKick}) {
            if (c.command != NeutralButton(bit)) continue;
            uint32_t condition[NextParameter + 1]{};
            if (c.flags != flags::Direct || !c.requirements ||
                !read(c.requirements, condition, sizeof(condition)) || condition[0] || condition[1] ||
                condition[NextId] != req::End) return 0;
            mask |= bit;
        }
    }
    return 0;
}

// A stance attack may open buffered neutral attacks on the last tick of
// the parent, before its idle stance starts. Require all four buttons and
// an unconditional default exit on the earliest neutral attack tick.
template<class Read>
int ReadAttackExitFrame(uintptr_t move, int recovery, Read read) {
    using namespace cancel_format;
    uintptr_t list = 0;
    if (!move || !read(move + MoveListOffset, &list, sizeof(list)) || !list) return 0;
    int mask = 0, first = recovery, last = 0, idle = 0;
    for (int i = 0; i < ListScanLimit; ++i) {
        stance_metadata::Cancel c{};
        if (!read(list + i * sizeof(c), &c, sizeof(c))) return 0;
        if (i == 0 && c.start > 1 && c.transition < c.end && (c.command >> CommandKindShift) == ButtonKind)
            return ReadBufferedAttackWindow(list, recovery, read);
        if (c.command == EndCommand)
            return c.transition == recovery && c.target == IdleAlias && mask == AllButtons &&
                first == idle && last <= first + 1 ? first + 1 : 0;
        if (idle || c.target >= FirstAlias || c.end != c.transition ||
            c.transition <= 1 || c.transition >= recovery) return 0;
        if (c.command && ((c.command >> CommandKindShift) != ButtonKind || c.start != 1 ||
            (c.flags != flags::Direct && c.flags != flags::AlternateButton))) return 0;
        int bit = 0;
        for (int b : {LeftPunch, RightPunch, LeftKick, RightKick})
            if (c.command == NeutralButton(b)) bit = b;
        if (c.command && !bit) continue;
        uint32_t condition[NextParameter + 1]{};
        if (!c.requirements || !read(c.requirements, condition, sizeof(condition)) ||
            condition[0] || condition[1] || condition[NextId] != req::End) return 0;
        if (bit && c.flags == flags::Direct && !(mask & bit)) {
            mask |= bit;
            if (first > c.transition) first = c.transition;
            if (last < c.transition) last = c.transition;
        } else if (!c.command && c.flags == flags::Automatic && c.start == c.transition) idle = c.transition;
        else return 0;
    }
    return 0;
}

// An earlier selector can no longer intercept this fixed, input-free
// route once its window has closed. Only accept that simple layout.
template<class Read>
AutoHandoff ReadAutoHandoff(uintptr_t move, int recovery, Read read) {
    using namespace cancel_format;
    uintptr_t list = 0;
    if (!move || !read(move + MoveListOffset, &list, sizeof(list)) || !list) return {};
    AutoHandoff route;
    for (int i = 0; i < ListScanLimit; ++i) {
        stance_metadata::Cancel c{};
        if (!read(list + i * sizeof(c), &c, sizeof(c))) return {};
        if (i == 0 && !c.command && c.flags == flags::StateMarker && c.target == IdleAlias &&
            c.start == 1 && c.transition == 1 && c.end == OpenEnd) {
            // A marker followed only by an untimed direct terminator plays
            // the entire attack, then enters the named recovery animation.
            stance_metadata::Cancel end{};
            if (!read(list + sizeof(c), &end, sizeof(end)) || end.command != EndCommand ||
                end.flags != flags::Direct || end.target >= FirstAlias ||
                end.start || end.end || end.transition || recovery <= 0) return {};
            route = {recovery, end.target};
            route.resets_at_recovery = true;
            return route;
        }
        if (c.command == EndCommand) return c.transition == recovery ? route : AutoHandoff{};
        if (route.frame) return {};
        if (c.command && c.flags == flags::Direct && c.start == 1 && c.end == 1 && c.transition == 1) continue;
        uint32_t condition[NextParameter + 1]{};
        if (c.command || c.flags != flags::Automatic || c.target >= FirstAlias ||
            c.start <= 1 || c.start >= recovery || c.start != c.end || c.end != c.transition ||
            !c.requirements || !read(c.requirements, condition, sizeof(condition)) ||
            condition[0] || condition[1] || condition[NextId] != req::End) return {};
        route = {c.transition, c.target};
    }
    return {};
}

// Timer-preserving automatic forks at recovery, or a button-state marker
// followed by an earlier commandless handoff. A button can also select
// between successors if the unconditional route fires on the same tick.
// GameLog still requires an observed timer-preserving transition to a strike.
template<class Read>
ForcedContinuation ReadForcedTargets(uintptr_t move, int recovery, Read read) {
    using namespace cancel_format;
    uintptr_t list = 0;
    if (!move || recovery <= 0 || !read(move + MoveListOffset, &list, sizeof(list)) || !list) return {};
    std::vector<int> targets;
    int fallback = -1;
    int marker_end = 0;
    bool entry_fork = false;
    std::vector<int> alternatives;
    for (int i = 0; i < ListScanLimit; ++i) {
        stance_metadata::Cancel c{};
        if (!read(list + i * sizeof(c), &c, sizeof(c))) return {};
        if (c.command == EndCommand) {
            // Some moves end the list with an untimed idle sentinel after
            // an unconditional handoff. Frame-one alternatives have expired.
            if (entry_fork && marker_end > 1 && targets.size() == 1 && fallback >= 0 &&
                alternatives.empty() && c.flags == flags::AliasExit && c.target == IdleAlias &&
                c.start == 0 && c.end == 0 && c.transition == 0)
                return {marker_end, targets};
            if (marker_end && targets.size() == 1 && c.transition == recovery) {
                bool idle_end = c.flags == flags::AliasExit && c.target == IdleAlias;
                bool same_end = c.flags == flags::Direct && c.target == fallback;
                if ((idle_end || same_end) && (alternatives.empty() || fallback >= 0)) {
                    targets.insert(targets.end(), alternatives.begin(), alternatives.end());
                    return {marker_end, targets};
                }
            }
            if (!marker_end && c.flags == flags::Direct && c.target == fallback && c.transition == recovery)
                return {recovery, targets};
            return {};
        }
        if (i == 0 && (c.command >> CommandKindShift) == ButtonKind && c.flags == flags::ButtonLatch && c.target == IdleAlias &&
            c.start == 1 && c.transition == 1 && c.end > 1 && c.end < recovery) {
            marker_end = c.end;
            continue;
        }
        // Any number of button selectors may precede the default. They
        // select *which* continuation runs, not whether the attack stops.
        if (targets.empty() && (i == 0 || !alternatives.empty()) &&
            (c.command >> CommandKindShift) == ButtonKind && c.flags == flags::Direct && c.target < FirstAlias &&
            c.start == 1 && c.end == c.transition && c.end > 1 && c.end < recovery &&
            (!marker_end || marker_end == c.end)) {
            alternatives.push_back(c.target);
            marker_end = c.end;
            continue;
        }
        // A persistent state marker can follow the fixed default as well
        // as precede it. It does not select a different successor.
        if (fallback >= 0 && marker_end && !c.command && c.flags == flags::StateMarker &&
            c.target == IdleAlias && c.start == 1 && c.end == OpenEnd && c.transition == 1) continue;
        if (c.command || fallback >= 0) return {};
        if (!marker_end && targets.empty() && alternatives.empty() && c.flags == flags::Automatic &&
            c.target < FirstAlias && c.start == 1 && c.end == 1 && c.transition == 1) {
            uint32_t condition[NextParameter + 1]{};
            if (!c.requirements || !read(c.requirements, condition, sizeof(condition)) ||
                !condition[0] || condition[NextId] != req::End) return {};
            entry_fork = true;
            continue;
        }
        if (!marker_end && (c.flags == flags::StateMarker || c.flags == flags::AlternateMarker)) continue;
        if (marker_end && c.flags == flags::StateMarker && c.target == IdleAlias && targets.empty() && alternatives.empty()) continue;
        // An early commandless fork need not have an input selector at all.
        if (!marker_end && targets.empty() && c.flags == flags::Automatic && c.start > 0 &&
            c.start == c.end && c.end == c.transition && c.end < recovery) marker_end = c.end;
        int frame = marker_end ? marker_end : recovery;
        if (c.flags != flags::Automatic || c.start != frame || c.end != frame ||
            c.transition != frame || c.target >= FirstAlias) return {};
        uint32_t condition[NextParameter + 1]{};
        if (!c.requirements || !read(c.requirements, condition, sizeof(condition)) || condition[NextId] != req::End) return {};
        if (marker_end && ((condition[0] != 0 && condition[0] != req::ForkCondition) || condition[1] != 0)) return {};
        if (!condition[0] && !condition[1]) fallback = c.target;
        targets.push_back(c.target);
    }
    return {};
}

// Some stances latch button input, then dispatch it through a commandless
// handoff. Buffered and default routes all enter an intermediate pose on the
// same tick (req::PoseTimer supplies its initial timer); startup can begin one tick later.
template<class Read>
int ReadBufferedHandoffFrame(uintptr_t list, Read read) {
    using namespace cancel_format;
    int buttons = 0, frame = 0, pose = 0;
    bool buffered = false, fallback = false;
    for (int i = 0; i < ListScanLimit; ++i) {
        stance_metadata::Cancel c{};
        if (!read(list + i * sizeof(c), &c, sizeof(c))) return 0;
        if (c.command == EndCommand)
            return buttons == BothPunches && buffered && fallback ? frame + 1 : 0;
        uint32_t r[NextParameter + 1]{};
        if (!c.requirements || !read(c.requirements, r, sizeof(r))) return 0;
        if (c.flags == flags::ButtonLatch && r[0] == req::DirectionLatch && r[NextId] == req::End &&
            (c.command == 2 || c.command == 0x10) &&
            c.transition == frame - 1 && c.end == frame) continue;
        if (c.transition <= 0 || c.transition >= OpenEnd || c.start < 1 ||
            c.start > c.transition || c.end < c.transition || (frame && frame != c.transition)) return 0;
        frame = c.transition;
        if (c.flags == flags::Automatic && !c.command && r[0] == req::PoseTimer && r[NextId] == req::End) {
            if (fallback || c.start != frame || c.end != frame ||
                !r[1] || r[1] > OpenEnd || (pose && pose != r[1])) return 0;
            pose = r[1];
            fallback = true;
            continue;
        }
        uint32_t end = 0;
        if (r[0] != req::StanceBuffer || r[1] != 1 || !read(c.requirements + 2 * RequirementBytes, &end, sizeof(end)) ||
            end != req::End) return 0;
        if (c.flags == flags::ButtonLatch && c.command && r[NextId] == req::LatchedInput && r[NextParameter] == 1) {
            if (c.command == NeutralButton(LeftPunch)) buttons |= LeftPunch;
            if (c.command == NeutralButton(RightPunch)) buttons |= RightPunch;
        } else if (c.flags == flags::Automatic && !c.command && c.start == frame &&
            r[NextId] == req::PoseTimer && r[NextParameter] && r[NextParameter] <= OpenEnd && (!pose || pose == r[NextParameter])) {
            buffered = true;
            pose = r[NextParameter];
        } else return 0;
    }
    return 0;
}

// A staged exit enters an intermediate animation at the timer specified by
// req::PoseTimer. Buffered buttons take that route one tick before the automatic
// handoff; the first attack starts on the following tick. Accept only a whole
// list of matching routes with one shared requirement and one automatic exit.
template<class Read>
int ReadStagedAttackFrame(uintptr_t list, Read read) {
    using namespace cancel_format;
    uintptr_t requirement = 0;
    int buttons = 0, automatic = 0, neutral_mask = 0;
    for (int i = 0; i < ListScanLimit; ++i) {
        stance_metadata::Cancel c{};
        if (!read(list + i * sizeof(c), &c, sizeof(c))) return 0;
        if (c.command == EndCommand)
            return neutral_mask == BothPunches && automatic > 1 && buttons == automatic - 1 ? automatic : 0;
        if (!requirement) {
            uint32_t condition[NextParameter + 1]{};
            if (!c.requirements || !read(c.requirements, condition, sizeof(condition)) ||
                condition[0] != req::PoseTimer || !condition[1] || condition[NextId] != req::End) return 0;
            requirement = c.requirements;
        }
        if (c.requirements != requirement) return 0;
        if (!c.command && c.flags == flags::Automatic && !automatic &&
            c.start == c.end && c.end == c.transition) {
            automatic = c.transition;
        } else if ((c.command >> CommandKindShift) == ButtonKind && c.flags == flags::Direct && c.start == 1 &&
            c.transition >= c.start && c.transition <= c.end && (!buttons || buttons == c.transition)) {
            buttons = c.transition;
            if (c.command == NeutralButton(LeftPunch)) neutral_mask |= LeftPunch;
            if (c.command == NeutralButton(RightPunch)) neutral_mask |= RightPunch;
        } else return 0;
    }
    return 0;
}

// Recognize a complete, unambiguous set of four directionless single-button
// exits. Directional cancels can be evasions rather than standing attacks.
template<class Read>
int ReadNeutralAttackFrame(uintptr_t move, Read read) {
    using namespace cancel_format;
    using stance_metadata::Cancel;
    uintptr_t list = 0;
    if (!move || !read(move + MoveListOffset, &list, sizeof(list)) || !list) return 0;
    int mask = 0, frame = 0;
    for (int i = 0; i < ListScanLimit; ++i) {
        Cancel c{};
        if (!read(list + i * sizeof(c), &c, sizeof(c))) return 0;
        if (c.command == EndCommand) return mask == AllButtons ? frame : 0;
        if (c.command == GroupCommand) return 0; // Nested cancel group, not decoded.
        for (int bit : {LeftPunch, RightPunch, LeftKick, RightKick}) {
            if (c.command != NeutralButton(bit)) continue;
            if (c.flags == flags::ButtonLatch) return ReadBufferedHandoffFrame(list, read);
            uint32_t condition[NextParameter + 1]{}; // Two requirement ID/parameter pairs, stride 0x14.
            if (c.flags != flags::Direct || c.start < 1 || c.transition < c.start ||
                c.transition > c.end || !c.requirements ||
                !read(c.requirements, condition, sizeof(condition)) ||
                condition[NextId] != req::End ||
                (frame && frame != c.transition)) return 0;
            if (condition[0] == req::PoseTimer) return ReadStagedAttackFrame(list, read);
            if (condition[0] != 0 || condition[1] != 0) return 0;
            frame = c.transition;
            mask |= bit;
        }
    }
    return 0;
}
