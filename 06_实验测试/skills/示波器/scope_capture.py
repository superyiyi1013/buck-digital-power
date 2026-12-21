#!/usr/bin/env python3
"""Read RIGOL DS1104Z Plus settings/measurements/waveform/screenshot over USB VISA.

Uses only Python standard library (ctypes) and the system visa32.dll.
"""

import argparse
import csv
import ctypes
import datetime
import math
import os
import sys
import time

DEFAULT_RESOURCE = "USB0::0x1AB1::0x04CE::DS1ZC234706278::INSTR"
VISA_DLL = r"C:\Windows\System32\visa32.dll"
VI_ATTR_TMO_VALUE = 1073676312

MEASURE_ITEMS = ["VPP", "VMAX", "VMIN", "VAVG", "VRMS", "FREQ", "RTIME", "FTIME", "PER"]
MEASURE_ALIASES = {"RMS": "VRMS", "RISE": "RTIME", "FALL": "FTIME", "FREQUENCY": "FREQ", "PERIOD": "PER"}


class VisaScope:
    def __init__(self, resource, timeout_ms=10000):
        self.v = ctypes.windll.LoadLibrary(VISA_DLL)
        self.rm = ctypes.c_ulong()
        st = self.v.viOpenDefaultRM(ctypes.byref(self.rm))
        if st != 0:
            raise RuntimeError(f"viOpenDefaultRM failed: {st}")
        self.vi = ctypes.c_ulong()
        st = self.v.viOpen(self.rm, resource.encode("ascii"), 0, 0, ctypes.byref(self.vi))
        if st != 0:
            raise RuntimeError(f"viOpen failed: {st} (resource={resource})")
        self.v.viSetAttribute(self.vi, VI_ATTR_TMO_VALUE, timeout_ms)

    def write(self, cmd):
        n = ctypes.c_uint()
        st = self.v.viWrite(self.vi, (cmd + "\n").encode("ascii"), len(cmd) + 1, ctypes.byref(n))
        if st < 0:
            raise RuntimeError(f"viWrite failed: {st} ({cmd})")

    def query(self, cmd):
        buf = ctypes.create_string_buffer(4096)
        n = ctypes.c_uint()
        self.write(cmd)
        st = self.v.viRead(self.vi, buf, 4095, ctypes.byref(n))
        if st < 0:
            raise RuntimeError(f"viRead failed: {st} ({cmd})")
        return buf.raw[: n.value].decode("ascii", "replace").strip()

    def query_binary(self, cmd):
        self.write(cmd)
        n = ctypes.c_uint()
        buf = ctypes.create_string_buffer(65536)
        chunks = []
        total = None
        while True:
            st = self.v.viRead(self.vi, buf, 65535, ctypes.byref(n))
            if n.value:
                chunks.append(buf.raw[: n.value])
            data = b"".join(chunks)
            if total is None and len(data) >= 12 and data.startswith(b"#"):
                nd = int(data[1:2])
                if len(data) >= 2 + nd:
                    total = 2 + nd + int(data[2 : 2 + nd])
            if total is not None and len(data) >= total:
                break
            if st < 0 or n.value == 0:
                break
        data = b"".join(chunks)
        if data.startswith(b"#"):
            nd = int(data[1:2])
            ln = int(data[2 : 2 + nd])
            data = data[2 + nd : 2 + nd + ln]
        return data

    def close(self):
        try:
            self.v.viClose(self.vi)
        finally:
            self.v.viClose(self.rm)


def parse_preamble(text):
    p = [x.strip() for x in text.split(",")]
    if len(p) < 10:
        raise RuntimeError(f"invalid preamble: {text}")
    return {
        "points": int(p[2]),
        "xinc": float(p[4]),
        "xorig": float(p[5]),
        "yinc": float(p[7]),
        "yorig": float(p[8]),
        "yref": float(p[9]),
    }


def configure_measurements(scope, channel, items):
    scope.write(":MEAS:CLEar")
    time.sleep(0.5)
    for raw in items:
        item = raw.strip().upper()
        item = MEASURE_ALIASES.get(item, item)
        if item not in MEASURE_ITEMS:
            print(f"skip unknown measurement item: {raw}")
            continue
        scope.write(f":MEAS:ITEM {item},CHAN{channel}")
        time.sleep(0.35)
    time.sleep(0.3)


def capture_waveform(scope, channel, outdir, prefix):
    scope.write(f":WAV:SOUR CHAN{channel}")
    scope.write(":WAV:MODE NORM")
    scope.write(":WAV:FORM BYTE")
    pre = scope.query(":WAV:PRE?")
    meta = parse_preamble(pre)
    raw = scope.query_binary(":WAV:DATA?")
    pts = meta["points"]
    if pts <= 0 or len(raw) < pts:
        print(f"warning: invalid waveform points={pts}, got bytes={len(raw)}")
        return None
    payload = raw[:pts]
    vals = [(b - meta["yorig"] - meta["yref"]) * meta["yinc"] for b in payload]
    mv = [v * 1000.0 for v in vals]
    avg = sum(mv) / len(mv)
    vpp = max(mv) - min(mv)
    rms_ac = math.sqrt(sum((x - avg) ** 2 for x in mv) / len(mv))
    csv_path = os.path.join(outdir, f"{prefix}_waveform.csv")
    with open(csv_path, "w", newline="", encoding="utf-8-sig") as f:
        w = csv.writer(f)
        w.writerow(["index", "time_s", "voltage_V", "raw_byte"])
        for i, (v, b) in enumerate(zip(vals, payload)):
            w.writerow([i, f"{meta['xorig'] + i * meta['xinc']:.9g}", f"{v:.6f}", b])
    print(f"waveform: points={pts}, xinc={meta['xinc']}, min={min(mv):.2f} mV, max={max(mv):.2f} mV, "
          f"Vpp={vpp:.2f} mV, avg={avg:.2f} mV, Rms(AC)={rms_ac:.2f} mV")
    print("saved:", csv_path)
    return {"csv": csv_path, "vpp_mv": vpp, "rms_ac_mv": rms_ac, "min_mv": min(mv), "max_mv": max(mv)}


def capture_screenshot(scope, outdir, prefix):
    data = scope.query_binary(":DISP:DATA?")
    if not data:
        print("warning: empty screenshot data")
        return None
    if data.startswith(b"BM"):
        path = os.path.join(outdir, f"{prefix}_screenshot.bmp")
        with open(path, "wb") as f:
            f.write(data)
        print("saved:", path)
        return path
    print(f"warning: screenshot is not BMP (head={data[:8]!r})")
    return None


def print_info(scope, channel):
    print("IDN:", scope.query("*IDN?"))
    cmds = [
        ":TRIG:STAT?", ":CHAN1:DISP?", ":CHAN1:COUP?", ":CHAN1:BWL?", ":CHAN1:PROB?",
        ":CHAN1:SCAL?", ":CHAN1:OFFS?", ":TIM:MAIN:SCAL?", ":TIM:MAIN:OFFS?",
        ":ACQ:TYPE?", ":ACQ:SRAT?", ":TRIG:MODE?", ":TRIG:EDGE:SOUR?", ":TRIG:EDGE:SLOPE?",
        ":TRIG:EDGE:LEV?",
    ]
    print("settings:")
    for c in cmds:
        try:
            print(f"  {c} {scope.query(c)}")
        except Exception as e:
            print(f"  {c} ERR {e}")
    print("measurements:")
    for item in MEASURE_ITEMS:
        try:
            print(f"  {item}={scope.query(f':MEAS:ITEM? {item},CHAN{channel}')}")
        except Exception as e:
            print(f"  {item} ERR {e}")


def main():
    ap = argparse.ArgumentParser(description="Read RIGOL DS1104Z Plus over USB VISA")
    ap.add_argument("--resource", default=DEFAULT_RESOURCE)
    ap.add_argument("--channel", type=int, default=1)
    ap.add_argument("--outdir", default=".")
    ap.add_argument("--prefix", default=None)
    ap.add_argument("--info-only", action="store_true")
    ap.add_argument("--set-measure", default=None, help="comma-separated items, e.g. VPP,VMAX,VMIN,FREQ,VRMS")
    ap.add_argument("--no-csv", action="store_true")
    ap.add_argument("--no-shot", action="store_true")
    args = ap.parse_args()

    prefix = args.prefix or datetime.datetime.now().strftime("scope_%Y%m%d_%H%M%S")
    os.makedirs(args.outdir, exist_ok=True)
    scope = VisaScope(args.resource)
    try:
        if args.set_measure:
            configure_measurements(scope, args.channel, args.set_measure.split(","))
        print_info(scope, args.channel)
        if args.info_only:
            return
        if not args.no_csv:
            capture_waveform(scope, args.channel, args.outdir, prefix)
        if not args.no_shot:
            capture_screenshot(scope, args.outdir, prefix)
    finally:
        scope.close()


if __name__ == "__main__":
    try:
        sys.stdout.reconfigure(encoding="utf-8")
    except Exception:
        pass
    main()
