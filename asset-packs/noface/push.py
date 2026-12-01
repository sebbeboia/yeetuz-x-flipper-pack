#!/usr/bin/env python3
"""Push an anim + manifest to /ext/asset_packs/YEETUZ-OPS over the Flipper serial CLI.
Skips files whose md5 already matches, verifies every write by md5, and reconnects
automatically when the (flaky) USB serial drops.   usage: push.py [port] [anim]"""
import hashlib, os, sys, termios, time
import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyACM0"
ANIM = sys.argv[2] if len(sys.argv) > 2 else "noface"
BASE = "/ext/asset_packs/YEETUZ-OPS/Anims"
LOCAL = os.path.expanduser("~/flipper-yeetuz-ops-pack/asset_packs/YEETUZ-OPS/Anims")
FILES = ["manifest.txt"] + [f"{ANIM}/{f}" for f in sorted(os.listdir(os.path.join(LOCAL, ANIM)))]

ser = None


def connect(wait=30):
    global ser
    if ser is not None:
        try: ser.close()
        except Exception: pass
    end = time.time() + wait
    while time.time() < end:
        try:
            ser = serial.Serial(PORT, 230400, timeout=1)
            time.sleep(0.5)
            ser.write(b"\r"); read_until([">: "], 3)
            return
        except (serial.SerialException, OSError, termios.error):
            time.sleep(1)
    raise SystemExit(f"could not (re)open {PORT}")


def read_until(markers, timeout=5):
    end = time.time() + timeout; buf = b""
    while time.time() < end:
        n = ser.read(512)
        if n:
            buf += n
        if any(m.encode() in buf for m in markers):
            break
    return buf


def cmd(line, timeout=5):
    ser.reset_input_buffer()
    ser.write((line + "\r").encode()); ser.flush()
    return read_until([">: "], timeout).decode("utf-8", "replace")


def put(local, remote):
    size = os.path.getsize(local)
    cmd("storage remove " + remote)          # write_chunk appends -> remove first
    ser.reset_input_buffer()
    ser.write(f"storage write_chunk {remote} {size}\r".encode()); ser.flush()
    read_until(["Ready", "ready"], 5)
    with open(local, "rb") as f:
        ser.write(f.read()); ser.flush()
    read_until([">: "], 8)


connect()
try:
    cmd(f"storage mkdir {BASE}/{ANIM}")
except (serial.SerialException, OSError, termios.error):
    connect(); cmd(f"storage mkdir {BASE}/{ANIM}")
ok = True
for rel in FILES:
    local, remote = os.path.join(LOCAL, rel), f"{BASE}/{rel}"
    want = hashlib.md5(open(local, "rb").read()).hexdigest()
    for attempt in range(5):
        try:
            if want in cmd("storage md5 " + remote):
                print(f"  OK  {remote}  already matches")
                break
            put(local, remote)
            if want in cmd("storage md5 " + remote):
                print(f"  OK  {remote}  written")
                break
            print(f"  retry {attempt + 1}: {remote} md5 mismatch")
        except (serial.SerialException, OSError, termios.error) as e:
            print(f"  link dropped ({e.__class__.__name__}), reconnecting...")
            connect()
    else:
        ok = False
        print(f"  FAIL {remote}")
print("listing:", cmd(f"storage list {BASE}/{ANIM}").count("[F]"), "files on device")
ser.close()
sys.exit(0 if ok else 1)
