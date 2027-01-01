#!/usr/bin/env python3
"""Transparent Minecraft packet proxy with logging.

Usage:
    python packet_proxy.py [listen_port] [target_host] [target_port]

Example (compare a vanilla client against our client on the same server):
    python packet_proxy.py 25566 3c3u.org 25565
    then connect the vanilla client to  127.0.0.1:25566
    then connect the native client to   127.0.0.1:25566

What it can log:
  * handshake / login / configuration phase: every packet id + size (plaintext)
  * after the encryption request/response: the stream is AES-CFB8 encrypted and
    cannot be decoded without the shared secret, so it logs byte counts and
    timing per direction (still enough to compare packet cadence and volume).

Output: proxy_<host>_<time>.log in the current directory.
"""
import socket, struct, sys, threading, time, zlib

LISTEN = int(sys.argv[1]) if len(sys.argv) > 1 else 25566
THOST = sys.argv[2] if len(sys.argv) > 2 else '3c3u.org'
TPORT = int(sys.argv[3]) if len(sys.argv) > 3 else 25565
LOG = 'proxy_%s_%s.log' % (THOST.replace('.', '_'), time.strftime('%H%M%S'))
T0 = time.time()
lock = threading.Lock()
logf = open(LOG, 'w', encoding='utf-8')

def log(*a):
    with lock:
        line = "[%8.3f] %s" % (time.time() - T0, " ".join(str(x) for x in a))
        print(line, flush=True)
        logf.write(line + "\n")
        logf.flush()

# ---------------------------------------------------------------- varint
def read_varint(buf, i):
    v = 0; sh = 0
    while True:
        if i >= len(buf):
            return None, i
        b = buf[i]; i += 1
        v |= (b & 0x7F) << sh
        if not (b & 0x80):
            return v, i
        sh += 7
        if sh > 35:
            return None, i

class Direction:
    """Parses the framed stream of one direction and logs packet ids."""
    def __init__(self, name, peer):
        self.name = name
        self.peer = peer
        self.buf = bytearray()
        self.compression = -1
        self.encrypted = False
        self.bytes_total = 0
        self.packets = 0

    def feed(self, data):
        self.bytes_total += len(data)
        if self.encrypted:
            return
        self.buf += data
        while True:
            length, i = read_varint(self.buf, 0)
            if length is None or len(self.buf) < i + length:
                return
            body = bytes(self.buf[i:i + length])
            del self.buf[:i + length]
            self.packet(body)

    def packet(self, body):
        if self.compression >= 0:
            dlen, j = read_varint(body, 0)
            if dlen is None:
                self.encrypted = True
                return
            if dlen > 0:
                try:
                    body = zlib.decompress(body[j:])
                except Exception:
                    self.encrypted = True
                    return
            else:
                body = body[j:]
        pid, k = read_varint(body, 0)
        if pid is None:
            return
        self.packets += 1
        log("%s pid=%-3d len=%-4d%s" % (self.name, pid, len(body), "  (handshake)" if self.name == "C->S" and self.packets == 1 else ""))
        # state transitions we must track
        if self.name == "S->C" and self.compression < 0 and pid == 3 and body:
            th, _ = read_varint(body, 1)
            if th is not None and 0 <= th <= 1 << 20:
                self.compression = th
                self.peer.compression = th
                log("    (compression threshold=%d)" % th)
        if pid == 1 and len(body) <= 260 and self.name in ("C->S", "S->C"):
            # EncryptionRequest/Response both carry a shared-secret blob;
            # after these the stream is encrypted.
            if self.name == "S->C" or (self.name == "C->S" and not self.encrypted):
                self.encrypted = True
                self.peer.encrypted = True
                log("    (stream encrypted from here on: byte counting only)")

def pump(src, dst, d):
    try:
        while True:
            data = src.recv(65536)
            if not data:
                break
            d.feed(data)
            dst.sendall(data)
    except Exception:
        pass
    finally:
        try: dst.shutdown(socket.SHUT_WR)
        except Exception: pass
        log("%s closed (packets=%d bytes=%d)" % (d.name, d.packets, d.bytes_total))

def stats(up, down):
    last_u = last_d = 0
    while True:
        time.sleep(1.0)
        du = up.bytes_total - last_u
        dd = down.bytes_total - last_d
        last_u, last_d = up.bytes_total, down.bytes_total
        log("BYTES up=%d/s down=%d/s (enc=%s)" % (du, dd, up.encrypted))

def encode_varint(v):
    out = bytearray()
    while True:
        if (v & ~0x7F) == 0:
            out.append(v); return bytes(out)
        out.append((v & 0x7F) | 0x80); v >>= 7

def rewrite_handshake(cs, ss, up):
    """Read the first frame (handshake), rewrite the host/port to the real target,
    forward it, and return False if the client sent nothing."""
    buf = b''
    while True:
        data = cs.recv(4096)
        if not data:
            return False
        buf += data
        length, i = read_varint(buf, 0)
        if length is None:
            continue
        if len(buf) < i + length:
            continue
        break
    body = buf[i:i + length]
    pid, k = read_varint(body, 0)
    proto, k2 = read_varint(body, k)
    hlen, k3 = read_varint(body, k2)
    host = body[k3:k3 + hlen].decode('utf-8', 'ignore')
    rest = body[k3 + hlen:]                     # port u16 + next_state varint
    rebuilt = encode_varint(0) + encode_varint(proto or 0) + \
              encode_varint(len(THOST)) + THOST.encode() + rest
    frame = encode_varint(len(rebuilt)) + rebuilt
    log("C->S handshake host='%s' -> rewritten to '%s' (rest kept)" % (host, THOST))
    up.feed(frame)
    ss.sendall(frame)
    leftover = buf[i + length:]        # the client usually pipelines login_start in the same segment
    if leftover:
        up.feed(leftover)
        ss.sendall(leftover)
    return True

def handle(cs):
    try:
        ss = socket.create_connection((THOST, TPORT), timeout=15)
    except Exception as e:
        log("cannot reach %s:%d (%s)" % (THOST, TPORT, e))
        cs.close(); return
    cs.settimeout(None); ss.settimeout(None)
    up = Direction("C->S", None)
    down = Direction("S->C", None)
    up.peer = down; down.peer = up
    log("connected to %s:%d" % (THOST, TPORT))
    try:
        if not rewrite_handshake(cs, ss, up):
            cs.close(); ss.close(); return
    except Exception as e:
        log("handshake rewrite failed (%s)" % e)
        cs.close(); ss.close(); return
    threading.Thread(target=stats, args=(up, down), daemon=True).start()
    t1 = threading.Thread(target=pump, args=(cs, ss, up), daemon=True)
    t2 = threading.Thread(target=pump, args=(ss, cs, down), daemon=True)
    t1.start(); t2.start(); t1.join(); t2.join()
    cs.close(); ss.close()
    log("session end")

def main():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(('127.0.0.1', LISTEN)); s.listen(8)
    log("listening 127.0.0.1:%d -> %s:%d   log=%s" % (LISTEN, THOST, TPORT, LOG))
    while True:
        c, _ = s.accept()
        threading.Thread(target=handle, args=(c,), daemon=True).start()

main()
