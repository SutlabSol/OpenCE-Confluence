/*
SPV3_COOP.H

SPV3 Campaign Co-op & Firefight Co-op runtime controller and network sync for
OpenCE Confluence.
*/

#ifndef __SPV3_COOP_H
#define __SPV3_COOP_H
#pragma once

#include "cseries.h"

void spv3_coop_initialize_for_new_map(void);
void spv3_coop_dispose_from_old_map(void);
void spv3_coop_post_hs_tick(void);
void spv3_coop_hud_draw(short local_player_index);

boolean spv3_coop_player_may_respawn(long player_index);
boolean spv3_coop_suppress_dead_camera(void);
boolean spv3_coop_fast_spawn(void);
void spv3_coop_host_note_loadout_ui_opened(void);
boolean spv3_coop_client_handle_widget_script(char const *script_name);

/* Host/client distributed sync (_distributed_message_confluence_spv3 = 108, request = 111) */
void spv3_coop_host_tick(void);
word spv3_coop_entry_size(void);
void spv3_coop_handle_message(void const *entries, short count);
word spv3_coop_request_entry_size(void);
void spv3_coop_handle_request(long machine_index, void const *entries, short count);

#endif /* __SPV3_COOP_H */
