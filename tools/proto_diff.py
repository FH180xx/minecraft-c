"""Diff the packet ids we use across 1.21.8 / 1.21.9 / 26.1 (772 / 773 / 775)."""
import io
import json

FILES = [
    ('772', 'tools/protocol_1_21_8.json'),
    ('773', 'tools/protocol_1.21.9.json'),
    ('775', 'tools/protocol_26.1.json'),
]

WANT = {
    ('login', 'toServer'): ['login_start', 'encryption_response', 'login_plugin_response',
                            'login_acknowledged'],
    ('login', 'toClient'): ['disconnect', 'encryption_begin', 'success', 'compress',
                            'login_plugin_request'],
    ('configuration', 'toServer'): ['client_information', 'cookie_response', 'plugin_message',
                                    'finish_configuration', 'keep_alive', 'pong',
                                    'resource_pack_receive', 'select_known_packs'],
    ('configuration', 'toClient'): ['cookie_request', 'plugin_message', 'disconnect',
                                    'finish_configuration', 'keep_alive', 'ping',
                                    'registry_data', 'add_resource_pack', 'feature_flags',
                                    'update_tags', 'select_known_packs'],
    ('play', 'toServer'): ['teleport_confirm', 'chunk_batch_received', 'client_command',
                           'settings', 'tick_end', 'keep_alive', 'player_loaded', 'position',
                           'position_look', 'look', 'plugin_message', 'pong', 'ping_request'],
    ('play', 'toClient'): ['bundle_delimiter', 'spawn_entity', 'player_info',
                           'sync_entity_position', 'rel_entity_move', 'entity_move_look',
                           'entity_look', 'entity_teleport', 'entity_destroy',
                           'chunk_batch_start', 'chunk_batch_finished', 'map_chunk',
                           'position', 'update_view_position', 'keep_alive', 'kick_disconnect',
                           'login', 'update_health', 'update_entity_velocity', 'update_time',
                           'player_remove', 'respawn'],
}

tables = {}
for ver, path in FILES:
    p = json.load(io.open(path, encoding='utf-8-sig'))
    t = {}
    for (state, side) in WANT:
        key = state
        try:
            types = p[key][side]['types']['packet']
        except KeyError:
            types = p[key][side]['types']['packet']
        mapping = types[1][0]['type'][1]['mappings']
        inv = {}
        for pid, name in mapping.items():
            inv[name] = int(pid, 16)
        t[(state, side)] = inv
    tables[ver] = t

rows = []
for (state, side), names in WANT.items():
    for name in names:
        vals = []
        for ver, _ in FILES:
            v = tables[ver][(state, side)].get(name)
            vals.append('-' if v is None else '0x%02X' % v)
        if len(set(vals)) > 1:
            rows.append('%-28s %-8s %-12s %s' % (state + '/' + side, name, vals[0],
                                                 '  '.join(vals)))

print('%-28s %-8s %-12s %s' % ('state/side', 'packet', '772', '772 / 773 / 775'))
for r in rows:
    print(r)
print()
print('total differing:', len(rows))
