// Quest live-join (中途加入) + reconnect state tracking — Xth 0.2.5 compatible semantics.
// Based on reverse engineering of quest_live_join_poll / quest_join_actor_* / yuzu_on_resumed.
// This module tracks the quest-layer state and peer GUIDs; the transport (room keeper) already
// reconnects dropped rooms. Guest entity placement is intentionally NOT done here: it depends on
// game version-specific entity table offsets that are not yet verified on this port.
#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    LJ_IDLE = 0,
    LJ_WAIT_ADMIT = 1,     // asked the host, waiting for admission
    LJ_LOADING = 2,        // admitted, loading the quest
    LJ_BUILDING = 3,       // creating the hunter entity
    LJ_LIVE = 4,           // playing together
    LJ_ERR_NOT_QUEST = 10,
    LJ_ERR_HOST_STATE = 11,
    LJ_ERR_WEAPON = 12,
    LJ_ERR_TIMEOUT = 13,
    LJ_ERR_FATAL = 14,
} LiveJoinState;

#define LJ_MAX_PEERS 8

typedef struct {
    uint32_t slot;         // node/actor slot
    uint32_t guid;         // peer identity (old_guid/new_guid from Xth's 328B peer record)
    uint8_t  ip[4];
    bool     present;
    bool     retiring;     // old connection being retired after a GUID change
} LiveJoinPeer;

typedef struct {
    LiveJoinState state;
    uint32_t room_id;      // hash of the room identity; 0 when not in a room
    uint32_t my_guid;
    uint32_t my_slot;
    LiveJoinPeer peers[LJ_MAX_PEERS];
    uint32_t reconnect_mask;  // slots that changed GUID (reconnected)
    uint32_t retiring_mask;   // slots whose old connection is retiring
    uint64_t deadline_ns;
} LiveJoinCtx;

extern LiveJoinCtx g_livejoin;

void livejoin_init(void);
void livejoin_tick(void);                 // call after ldn_tick / emsync_tick in the main loop
void livejoin_on_resume(void);            // call on transport resume after a drop
void livejoin_peer_changed(int slot, uint32_t old_guid, uint32_t new_guid, const uint8_t ip[4]);
LiveJoinState livejoin_state(void);
const char *livejoin_state_name(LiveJoinState s);
void livejoin_request(void);              // joiner: ask to join an ongoing quest
