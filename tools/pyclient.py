"""Minimal Minecraft 1.21.8 client probe for a local offline-mode server.

Speaks the login/configuration/play handshake over raw sockets (no encryption is
needed while the server is in offline mode) and prints which packets arrive, so
we can tell exactly what the server wants before it starts streaming chunks.

    python tools/pyclient.py [host] [port] [seconds]
"""
import io
import socket
import struct
import sys
import time
import zlib
from collections import Counter

HOST = sys.argv[1] if len(sys.argv) > 1 else '127.0.0.1'
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 25565
SECONDS = float(sys.argv[3]) if len(sys.argv) > 3 else 20.0
NAME = 'DumpProbe'

PROTO = 772


def vi(v):
    out = bytearray()
    u = v & 0xFFFFFFFF
    while True:
        b = u & 0x7F
        u >>= 7
        if u:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def rvi(buf, pos):
    val = 0
    shift = 0
    while True:
        b = buf[pos]
        pos += 1
        val |= (b & 0x7F) << shift
        if not (b & 0x80):
            return val, pos
        shift += 7


def s(text):
    raw = text.encode('utf-8')
    return vi(len(raw)) + raw


class Conn:
    def __init__(self):
        self.sock = socket.create_connection((HOST, PORT), timeout=10)
        self.buf = b''
        self.threshold = -1
        self.compression_on = False

    def send(self, payload):
        body = bytearray()
        if self.compression_on:
            if len(payload) >= self.threshold:
                body += vi(len(payload))
                body += zlib.compress(payload)
            else:
                body += vi(0)
                body += payload
        else:
            body += payload
        self.sock.sendall(vi(len(body)) + bytes(body))

    def _recv_exact(self, n):
        while len(self.buf) < n:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise ConnectionError('closed')
            self.buf += chunk
        out = self.buf[:n]
        self.buf = self.buf[n:]
        return out

    def recv(self):
        length = 0
        shift = 0
        while True:
            b = self._recv_exact(1)[0]
            length |= (b & 0x7F) << shift
            if not (b & 0x80):
                break
            shift += 7
        body = self._recv_exact(length)
        if self.compression_on:
            uncompressed, pos = rvi(body, 0)
            if uncompressed == 0:
                return body[pos:]
            return zlib.decompress(body[pos:])
        return body


def packet(pkt_id, *parts):
    out = bytearray(vi(pkt_id))
    for p in parts:
        out += p
    return bytes(out)


def settings():
    return packet(0x00,
                  s('zh_cn'),
                  struct.pack('>b', 8),
                  vi(0),            # chat mode
                  b'\x01',          # chat colors
                  b'\x7f',          # skin parts
                  vi(1),            # main hand
                  b'\x00',          # text filtering
                  b'\x01',          # allow listings
                  vi(0))            # particle status


def run(variant):
    c = Conn()
    c.send(packet(0x00, vi(PROTO), s(HOST), struct.pack('>H', PORT), vi(2)))
    uuid = bytes(16)
    c.send(packet(0x00, s(NAME), uuid))

    state = 'login'
    t0 = time.time()
    last_tick = 0.0
    hist = Counter()
    first_chunk = None
    chunk_count = 0
    confirmed = False
    while time.time() - t0 < SECONDS:
        # keep-alive the client tick
        if state == 'play' and 'tick_end' in variant and time.time() - last_tick > 0.05:
            c.send(packet(0x0C))
            last_tick = time.time()
        c.sock.settimeout(0.2)
        try:
            body = c.recv()
        except socket.timeout:
            continue
        except ConnectionError:
            print('  connection closed by server')
            break
        pid, pos = rvi(body, 0)
        hist[pid] += 1
        if state == 'login':
            if pid == 0x03:
                thr, pos = rvi(body, pos)
                c.threshold = thr
                c.compression_on = True
            elif pid == 0x02:
                c.send(packet(0x03))
                c.send(settings())
                state = 'config'
            elif pid == 0x00:
                print('  login disconnect')
                break
        elif state == 'config':
            if pid == 0x0E:
                c.send(packet(0x07, vi(0)))
            elif pid == 0x03:
                c.send(packet(0x03))
                state = 'play'
        else:
            if pid == 0x27:
                if chunk_count == 0:
                    io.open('build/chunk_vanilla.bin', 'wb').write(body[pos:])
                    print('  dumped first map_chunk (%d bytes)' % (len(body) - pos))
                chunk_count += 1
                if first_chunk is None:
                    first_chunk = time.time() - t0
            elif pid == 0x41 and not confirmed:
                tid, _ = rvi(body, pos)
                c.send(packet(0x00, vi(tid)))
                confirmed = True
                if 'player_loaded' in variant:
                    c.send(packet(0x2B))
                if 'settings' in variant:
                    c.send(settings())
                if 'batch' in variant:
                    c.send(packet(0x0A, struct.pack('>f', 7.0)))
            elif pid == 0x0B:
                c.send(packet(0x0A, struct.pack('>f', 7.0)))
            elif pid == 0x1C:
                print('  KICKED')
    top = ', '.join('0x%02X:%d' % (k, v) for k, v in hist.most_common(14))
    print('  variant=%s chunks=%d first=%.2fs  ids: %s'
          % (','.join(variant) or '-', chunk_count,
             first_chunk if first_chunk is not None else -1, top))
    c.sock.close()


for variant in (
    {'tick_end', 'player_loaded'},
    set(),
):
    print('trying', sorted(variant) or 'bare teleport confirm only')
    try:
        run(variant)
    except Exception as exc:  # noqa: BLE001
        print('  error:', exc)
    time.sleep(1.0)
