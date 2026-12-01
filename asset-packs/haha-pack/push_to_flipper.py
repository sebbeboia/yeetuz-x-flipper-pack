#!/usr/bin/env python3
"""Push HAHA asset-pack til Flipper over serie-CLI (storage write_chunk).
Gjenbruker mønsteret fra ~/flipper-yeetuz-x-pack/push_to_flipper.py
"""
import serial, time, os, sys

PORT = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyACM0"
BASE = "/ext/asset_packs/HAHA"
LOCAL = os.path.expanduser("~/flipper-haha-pack/asset_packs/HAHA")

ser = serial.Serial(PORT, 230400, timeout=1)

def read_until(markers, timeout=5):
    if isinstance(markers, str): markers = [markers]
    end = time.time() + timeout; buf = b""
    while time.time() < end:
        n = ser.read(512)
        if n: buf += n
        if any(m.encode() in buf for m in markers): break
    return buf

def cmd(line, wait=">: ", timeout=5):
    ser.reset_input_buffer()
    ser.write((line + "\r").encode()); ser.flush()
    return read_until(wait, timeout)

def mkdir(path):
    cmd("storage mkdir " + path)

def put(local, remote):
    size = os.path.getsize(local)
    cmd("storage remove " + remote)          # write_chunk appender -> slett først
    ser.reset_input_buffer()
    ser.write(("storage write_chunk " + remote + " " + str(size) + "\r").encode()); ser.flush()
    read_until(["Ready", "ready"], 5)
    with open(local, "rb") as f:
        ser.write(f.read()); ser.flush()
    read_until(">: ", 8)

ser.write(b"\r"); read_until(">: ", 3)
mkdir("/ext/asset_packs")
count = 0
for root, dirs, files in os.walk(LOCAL):
    rel = os.path.relpath(root, LOCAL)
    rpath = BASE if rel == "." else BASE + "/" + rel.replace(os.sep, "/")
    mkdir(rpath)
    for fn in sorted(files):
        put(os.path.join(root, fn), rpath + "/" + fn)
        count += 1
        print("  ->", rpath + "/" + fn)

print(f"\n{count} filer lastet opp. Verifiserer:")
print(cmd("storage list " + BASE + "/Anims/ha_ha", timeout=5).decode("utf-8", "replace"))
print(cmd("storage list " + BASE + "/Anims", timeout=5).decode("utf-8", "replace"))
ser.close()
