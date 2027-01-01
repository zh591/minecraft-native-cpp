#!/usr/bin/env python3
"""Delay proxy with per-packet logging (plaintext local server, no encryption).

Usage: python delay_proxy_log.py <listen> <target_host> <target_port> <delay_ms>

Logs one line per C->S packet: <ms> pid=<id> len=<len>
and one per S->C packet is suppressed except counters, to keep the file small.
"""
import socket, sys, threading, time, zlib

LISTEN = int(sys.argv[1]) if len(sys.argv) > 1 else 25566
THOST = sys.argv[2] if len(sys.argv) > 2 else '127.0.0.1'
TPORT = int(sys.argv[3]) if len(sys.argv) > 3 else 25565
DELAY = (float(sys.argv[4]) if len(sys.argv) > 4 else 120.0) / 1000.0
T0 = time.time()
LOG = open("proxy_packets_%d.log" % int(time.time()), "w", encoding="utf-8")
lock = threading.Lock()

def log(msg):
    with lock:
        LOG.write(msg + "\n")
        LOG.flush()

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

class Parser:
    def __init__(self, name):
        self.name = name
        self.buf = bytearray()
        self.compression = -1

    def feed(self, data):
        self.buf += data
        while True:
            length, i = read_varint(self.buf, 0)
            if length is None or len(self.buf) < i + length:
                return
            body = bytes(self.buf[i:i + length])
            del self.buf[:i + length]
            self.packet(body)

    def packet(self, body):
        if self.compression < 0:
            # Heuristic: with compression enabled a small packet starts with the
            # dataLength varint 0 followed by the packet id.
            if len(body) >= 2 and body[0] == 0 and body[1] < 0x40:
                self.compression = 256
        if self.compression >= 0:
            dlen, j = read_varint(body, 0)
            if dlen is None:
                return
            if dlen > 0:
                try:
                    body = zlib.decompress(body[j:])
                except Exception:
                    return
            else:
                body = body[j:]
        pid, _ = read_varint(body, 0)
        if pid is None:
            return
        if self.name == "C->S":
            log("%.3f C->S pid=%d len=%d" % (time.time() - T0, pid, len(body)))
        # track compression threshold from set_compression (login state, id 3)
        if self.name == "S->C" and self.compression < 0 and pid == 3 and body:
            th, _ = read_varint(body, 1)
            if th is not None and 0 <= th <= 1 << 20:
                self.compression = th

def pump(src, dst, parser, delay, name):
    q = []
    qlock = threading.Lock()
    done = threading.Event()

    def sender():
        while True:
            with qlock:
                now = time.time()
                while q and q[0][0] <= now:
                    _, data = q.pop(0)
                    try:
                        dst.sendall(data)
                    except Exception:
                        return
                if done.is_set() and not q:
                    return
            time.sleep(0.002)

    t = threading.Thread(target=sender, daemon=True)
    t.start()
    try:
        while True:
            data = src.recv(65536)
            if not data:
                break
            parser.feed(data)
            with qlock:
                q.append((time.time() + delay, data))
    except Exception:
        pass
    finally:
        done.set(); t.join()
        try: dst.shutdown(socket.SHUT_WR)
        except Exception: pass

def handle(cs):
    try:
        ss = socket.create_connection((THOST, TPORT), timeout=15)
    except Exception as e:
        log("connect failed: %s" % e)
        cs.close(); return
    cs.settimeout(None); ss.settimeout(None)
    up = Parser("C->S"); down = Parser("S->C")
    log("%.3f session delay=%.0fms" % (time.time() - T0, DELAY * 1000))
    t1 = threading.Thread(target=pump, args=(cs, ss, up, DELAY, "C->S"), daemon=True)
    t2 = threading.Thread(target=pump, args=(ss, cs, down, DELAY, "S->C"), daemon=True)
    t1.start(); t2.start(); t1.join(); t2.join()
    cs.close(); ss.close()

def main():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(('127.0.0.1', LISTEN)); s.listen(8)
    print("listening %d -> %s:%d delay=%.0fms log=%s" % (LISTEN, THOST, TPORT, DELAY * 1000, LOG.name), flush=True)
    while True:
        c, _ = s.accept()
        threading.Thread(target=handle, args=(c,), daemon=True).start()

main()
