#!/usr/bin/env python3
"""TCP proxy that adds a fixed one-way delay in each direction.

Usage: python delay_proxy.py <listen_port> <target_host> <target_port> <delay_ms>

Used to reproduce public-server latency against the local Paper+Grim test server.
"""
import socket, sys, threading, time, heapq

LISTEN = int(sys.argv[1]) if len(sys.argv) > 1 else 25566
THOST = sys.argv[2] if len(sys.argv) > 2 else '127.0.0.1'
TPORT = int(sys.argv[3]) if len(sys.argv) > 3 else 25565
DELAY = (float(sys.argv[4]) if len(sys.argv) > 4 else 120.0) / 1000.0
T0 = time.time()

def log(*a):
    print("[%7.3f] %s" % (time.time() - T0, " ".join(str(x) for x in a)), flush=True)

def pump(src, dst, name, delay):
    """Read from src, forward to dst after `delay` seconds (preserving order)."""
    q = []
    lock = threading.Lock()
    done = threading.Event()

    def sender():
        while True:
            with lock:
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
            with lock:
                q.append((time.time() + delay, data))
    except Exception:
        pass
    finally:
        done.set()
        t.join()
        try:
            dst.shutdown(socket.SHUT_WR)
        except Exception:
            pass
        log(name, "closed")

def handle(cs):
    try:
        ss = socket.create_connection((THOST, TPORT), timeout=15)
    except Exception as e:
        log("cannot reach target:", e)
        cs.close(); return
    cs.settimeout(None); ss.settimeout(None)
    log("session delay=%.0fms" % (DELAY * 1000))
    t1 = threading.Thread(target=pump, args=(cs, ss, "C->S", DELAY), daemon=True)
    t2 = threading.Thread(target=pump, args=(ss, cs, "S->C", DELAY), daemon=True)
    t1.start(); t2.start(); t1.join(); t2.join()
    cs.close(); ss.close()

def main():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(('127.0.0.1', LISTEN)); s.listen(8)
    log("listening 127.0.0.1:%d -> %s:%d delay=%.0fms" % (LISTEN, THOST, TPORT, DELAY * 1000))
    while True:
        c, _ = s.accept()
        threading.Thread(target=handle, args=(c,), daemon=True).start()

main()
