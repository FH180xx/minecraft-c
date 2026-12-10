"""Readable handshake timeline from the packet trace (state machine driven)."""
import io

LOGIN_RX = {0x00: 'Disconnect', 0x01: 'Encryption Request', 0x02: 'Login Success',
            0x03: 'Set Compression', 0x04: 'Login Plugin Request'}
LOGIN_TX = {0x00: 'Login Start', 0x01: 'Encryption Response', 0x02: 'Login Plugin Response',
            0x03: 'Login Acknowledged'}
CFG_RX = {0x00: 'Cookie Request', 0x01: 'Plugin Message', 0x02: 'Disconnect',
          0x03: 'Finish Configuration', 0x04: 'Keep Alive', 0x05: 'Ping',
          0x07: 'Registry Data', 0x08: 'Remove Resource Pack', 0x09: 'Add Resource Pack',
          0x0A: 'Store Cookie', 0x0C: 'Feature Flags', 0x0D: 'Update Tags',
          0x0E: 'Select Known Packs'}
CFG_TX = {0x00: 'Client Information', 0x01: 'Cookie Response', 0x03: 'Finish Configuration',
          0x04: 'Keep Alive', 0x05: 'Pong', 0x06: 'Resource Pack Response',
          0x07: 'Select Known Packs'}
PLAY_RX = {0x00: 'Bundle Delimiter', 0x0B: 'Chunk Batch Finished', 0x0C: 'Chunk Batch Start',
           0x1C: 'Kick Disconnect', 0x26: 'Keep Alive', 0x27: 'Chunk Data',
           0x2B: 'Login (Join Game)', 0x41: 'Sync Player Position',
           0x57: 'Update View Position', 0x61: 'Update Health', 0x6A: 'Update Time',
           0x1F: 'Entity Velocity', 0x1E: 'Entity Status'}
PLAY_TX = {0x00: 'Teleport Confirm', 0x0A: 'Chunk Batch Received', 0x0B: 'Client Command',
           0x0C: 'Tick End', 0x0D: 'Settings', 0x1B: 'Keep Alive', 0x2B: 'Player Loaded'}

rows = []
for line in io.open('build/mc.log', encoding='utf-8', errors='replace'):
    if 'pkt RX' not in line and 'pkt TX' not in line:
        continue
    f = line.split()
    rows.append((f[1], int(f[2].split('=')[1], 16), int(f[3].split('=')[1])))

phase = 'login'
seen_handshake = False
timeline = []
for direction, pid, ln in rows:
    if phase == 'login':
        if direction == 'TX' and pid == 0x00:
            name = 'Login Start' if seen_handshake else 'Handshake (protocol 772, next=2)'
            seen_handshake = True
        else:
            name = LOGIN_RX.get(pid, '?') if direction == 'RX' else LOGIN_TX.get(pid, '?')
            if direction == 'TX' and pid == 0x03:
                phase = 'config'
    elif phase == 'config':
        name = CFG_RX.get(pid, '?') if direction == 'RX' else CFG_TX.get(pid, '?')
        if direction == 'TX' and pid == 0x03:
            phase = 'play'
    else:
        name = PLAY_RX.get(pid, '?') if direction == 'RX' else PLAY_TX.get(pid, '?')
    timeline.append((phase, direction, pid, ln, name))

print('traced packets:', len(timeline))
print('%-8s %-4s %-6s %-7s %s' % ('phase', 'dir', 'id', 'len', 'packet'))
for phase, direction, pid, ln, name in timeline[:38]:
    print('%-8s %-4s 0x%02X   %-7d %s' % (phase, direction, pid, ln, name))

print()
print('--- session summary ---')
counts = {}
for phase, direction, pid, ln, name in timeline:
    if name not in ('?', 'Chunk Data', 'Update Time', 'Entity Velocity', 'Entity Status',
                    'Bundle Delimiter'):
        counts[(direction, name)] = counts.get((direction, name), 0) + 1
for (direction, name), c in sorted(counts.items(), key=lambda kv: (kv[0][0], kv[0][1])):
    print('  %-4s %-28s x%d' % (direction, name, c))
chunks = sum(1 for t in timeline if t[4] == 'Chunk Data')
kicks = sum(1 for t in timeline if t[4] in ('Kick Disconnect', 'Disconnect'))
print()
print('chunk data packets: %d   disconnect/kick packets: %d' % (chunks, kicks))
