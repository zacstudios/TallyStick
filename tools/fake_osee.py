#!/usr/bin/env python3
"""Simulated OSEE GoStream for testing without the switcher.
usage: fake_osee.py [--legacy] [--step SECONDS] [--once]"""
import argparse, json, socket, struct, threading, time
a = argparse.ArgumentParser(); a.add_argument("--legacy", action="store_true")
a.add_argument("--step", type=float, default=3); a.add_argument("--once", action="store_true")
a.add_argument("--connect", metavar="STICK_IP", help="dial into a test_listen build")
a = a.parse_args(); z = 0 if a.legacy else 1

def crc(b):
    c = 0xFFFF
    for x in b:
        c ^= x
        for _ in range(8): c = (c >> 1) ^ 0xA001 if c & 1 else c >> 1
    return c
def pkt(o):
    p = json.dumps(o, separators=(",", ":")).encode()
    h = b"\xeb\xa6\0" + struct.pack("<H", len(p) + 2) + p
    return h + struct.pack("<H", crc(h))

tid = "autoTransition" if a.legacy else "transitionStatus"
S = {"version": ["2.2.0" if a.legacy else "2.3.1"], "keyCount": [1], "dskCount": [2], "multiSourceWindowCount": [0], "pgmIndex": [z + 1], "pvwIndex": [z + 2], tid: [0]}
if not a.legacy: S["inputList"] = [1, 2, 3, 4]
K = {("keyOnAir", 0): 0, ("keyType", 0): "PIP", ("pipFillSource", 0): z}
clients, seen = [], set()

def serve(c):
    b = b""
    try:
        while True:
            d = c.recv(4096)
            if not d: break
            b += d
            while len(b) >= 5 and len(b) >= 5 + struct.unpack("<H", b[3:5])[0]:
                n = struct.unpack("<H", b[3:5])[0]; f, b = b[:5 + n], b[5 + n:]
                assert crc(f[:-2]) == struct.unpack("<H", f[-2:])[0], "bad CRC from client"
                m = json.loads(f[5:-2]); i = m["id"]; seen.add(m["type"])
                k = (i, m.get("value", [None])[0])
                if i in S: r = {"id": i, "type": "get", "value": S[i]}
                elif k in K: r = {"id": i, "type": "get", "value": [k[1], K[k]]}
                else: r = {"id": "parse_error", "type": "err", "value": ["PARSE_ERROR_NOT_FOND_ID"]}
                c.sendall(pkt(r))
    except OSError: pass
    if c in clients: clients.remove(c)

def push(name, **kw):
    for k, v in kw.items():
        if k == "key": K[("keyOnAir", 0)] = v; m = {"id": "keyOnAir", "type": "pus", "value": [0, v]}
        else: S[k] = [v]; m = {"id": k, "type": "pus", "value": [v]}
        for c in list(clients): c.sendall(pkt(m))
    print(f"[sim] {name}", flush=True)

s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(("0.0.0.0", 19010)); s.listen(5)
def acc():
    while True:
        c, who = s.accept(); print("[sim] client", who[0], flush=True); clients.append(c)
        threading.Thread(target=serve, args=(c,), daemon=True).start()
if a.connect:
    while True:
        try: c = socket.create_connection((a.connect, 19010), 2); break
        except OSError: time.sleep(.3)
    c.settimeout(None); clients.append(c); print("[sim] connected to stick", flush=True)
    threading.Thread(target=serve, args=(c,), daemon=True).start()
else:
    threading.Thread(target=acc, daemon=True).start()
    print("[sim] listening", flush=True)
while not clients: time.sleep(.1)
time.sleep(a.step)
while True:
    for name, kw in [("cam1 preview  (expect PREVIEW)", dict(pvwIndex=z)), ("transition    (expect LIVE)", {tid: 1}),
                     ("cam1 program  (expect LIVE)", {"pgmIndex": z, "pvwIndex": z + 1, tid: 0}),
                     ("cam2 program  (expect OFF)", dict(pgmIndex=z + 1, pvwIndex=z + 2)),
                     ("cam1 PIP on   (expect LIVE)", dict(key=1)), ("cam1 PIP off  (expect OFF)", dict(key=0))]:
        push(name, **kw); time.sleep(a.step)
    if a.once: break
print("[sim] message types received:", seen)
