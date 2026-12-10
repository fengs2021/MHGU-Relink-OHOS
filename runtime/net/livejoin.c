// Quest live-join state tracking (see livejoin.h and docs/xth-re-livejoin.zh.md).
// Transport reconnection is handled by ldn.c's room keeper; this module tracks the quest-layer
// state machine and GUID-level peer identity. It deliberately does not touch guest entity tables.
#include <stdio.h>
#include <string.h>
#include "../config.h"
#include "../rt.h"
#include "net.h"
#include "livejoin.h"

LiveJoinCtx g_livejoin;

static const char *const STATE_NAMES[] = {
    "idle", "waiting for admission", "loading", "building hunter", "playing together",
    "", "", "", "", "", "not in a quest", "host not ready", "weapon unavailable",
    "timed out", "fatal error",
};
const char *livejoin_state_name(LiveJoinState s) {
    return (unsigned)s < sizeof STATE_NAMES / sizeof *STATE_NAMES ? STATE_NAMES[s] : "unknown";
}
LiveJoinState livejoin_state(void) { return g_livejoin.state; }

void livejoin_init(void) {
    memset(&g_livejoin, 0, sizeof g_livejoin);
    g_livejoin.state = LJ_IDLE;
}

// Xth quest_live_join_request: only ask when a room exists and the quest accepts live join.
void livejoin_request(void) {
    if (!ldn_net_up()) return;
    if (g_livejoin.state != LJ_IDLE) return;
    g_livejoin.state = LJ_WAIT_ADMIT;
    g_livejoin.deadline_ns = plat_now_ns() + 20000000000ull;  // 20 s; Xth's timeout is verified at 2.1 s per step
    LOG("[livejoin] requested: state=%s room=%08x\n", livejoin_state_name(g_livejoin.state), g_livejoin.room_id);
}

// Xth quest_live_join_poll+0x1818: a new GUID in the same slot means a reconnected peer
// (old_guid != new_guid), NOT an equality check.
void livejoin_peer_changed(int slot, uint32_t old_guid, uint32_t new_guid, const uint8_t ip[4]) {
    if (slot < 0 || slot >= LJ_MAX_PEERS) return;
    if (old_guid == new_guid) return;
    LOG("[livejoin] reconnect accepted slot=%u old_guid=%08x new_guid=%08x\n",
        (unsigned)slot, old_guid, new_guid);
    g_livejoin.reconnect_mask |= 1u << slot;
    g_livejoin.retiring_mask |= 1u << slot;
    g_livejoin.peers[slot].guid = new_guid;
    g_livejoin.peers[slot].retiring = true;
    if (ip) memcpy(g_livejoin.peers[slot].ip, ip, 4);
    g_livejoin.peers[slot].present = true;
}

// Called when the transport reports a resumed connection after a drop (Xth yuzu_on_resumed).
void livejoin_on_resume(void) {
    LOG("[livejoin] transport resumed after a drop: rejoining\n");
    g_livejoin.state = LJ_WAIT_ADMIT;
    g_livejoin.deadline_ns = plat_now_ns() + 20000000000ull;
    g_livejoin.reconnect_mask = 0;
    g_livejoin.retiring_mask = 0;
}

void livejoin_tick(void) {
    // State deadlines and stale peer retirement. Entity placement / monster snapshots are not
    // implemented here (unverified guest offsets); the state machine and logs still work so a
    // live-join attempt is observable and can be completed once those offsets are verified.
    uint64_t now = plat_now_ns();
    if (g_livejoin.state >= LJ_WAIT_ADMIT && g_livejoin.state <= LJ_BUILDING && g_livejoin.deadline_ns &&
        now >= g_livejoin.deadline_ns) {
        LOG("[livejoin] timed out in state %s\n", livejoin_state_name(g_livejoin.state));
        g_livejoin.state = LJ_ERR_TIMEOUT;
        g_livejoin.deadline_ns = 0;
    }
    for (int i = 0; i < LJ_MAX_PEERS; i++)
        if (g_livejoin.retiring_mask >> i & 1) {
            g_livejoin.peers[i].retiring = false;
            g_livejoin.retiring_mask &= ~(1u << i);
        }
}
