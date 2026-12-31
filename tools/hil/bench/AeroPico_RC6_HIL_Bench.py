#!/usr/bin/env python3
"""AeroPico-FC RC6 bench validator v2. Runs on the host, not on Pico.

Disconnect every actuator and use pico_bench firmware. The outbound whitelist
contains GCS heartbeat, read-only parameter list, SENSOR_CHECK and ordinary
DISARM (only on unexpected armed heartbeat). ARM/Force ARM are prohibited.
SIL replay is not physical HIL. Live requires pyserial.
"""
import argparse
from datetime import datetime, timezone
import json
import math
import re
import struct
import sys
import time
from pathlib import Path

VERSION = "2.0"
EXPECTED_PROFILE = "pico_bench"
EXPECTED_VERSION = "v1.0.0-rc6-bench"
CRC_EXTRA = {0: 50, 1: 124, 22: 220, 24: 24, 30: 39, 44: 221, 65: 118,
             74: 20, 77: 143, 148: 178, 253: 83}
MODULES = {"imu": 3, "mag": 4, "baro": 8, "gps": 32, "rc": 65536}
BENCH = re.compile(r"^FW_VERSION v?1\.0\.0-rc6-bench RP2350$")
SENSOR_RE = {
    "SENSOR_CHECK": re.compile(r"^SENSOR_CHECK IMU_([A-Z]+) BARO_([A-Z]+) MAG_([A-Z]+)$"),
    "SENSOR_HEALTH": re.compile(r"^SENSOR_HEALTH IMU=([A-Z]+) BARO=([A-Z]+) MAG=([A-Z]+)$"),
}
SENSOR_STATES = {"OK", "MISS", "OFF", "WARMUP", "STALE", "TIMEOUT", "INVALID"}


def timestamp():
    return datetime.now(timezone.utc).isoformat()


def crc(data, extra):
    c = 0xFFFF
    for b in (*data, extra):
        t = (b ^ c) & 255
        t = (t ^ (t << 4)) & 255
        c = ((c >> 8) ^ (t << 8) ^ (t << 3) ^ (t >> 4)) & 65535
    return c


class Parser:
    """MAVLink 1/2 Common subset plus unframed printable boot diagnostics."""
    def __init__(self):
        self.buf = bytearray()
        self.bad_crc = self.parse_errors = self.unknown = self.truncated = 0

    def finish(self):
        if self.buf:
            self.truncated += 1
            self.buf.clear()

    def feed(self, chunk):
        self.buf.extend(chunk)
        while self.buf:
            pos = next((i for i, b in enumerate(self.buf) if b in (0xFE, 0xFD)), len(self.buf))
            if pos:
                text = bytes(self.buf[:pos])
                del self.buf[:pos]
                yield "text", text
            if not self.buf:
                break
            v2 = self.buf[0] == 0xFD
            header = 10 if v2 else 6
            if len(self.buf) < header:
                break
            n = self.buf[1]
            # RC6 does not emit signed frames. Do not silently trust them.
            if v2 and self.buf[2] != 0:
                self.parse_errors += 1
                del self.buf[0]
                continue
            end = header + n
            total = end + 2
            if len(self.buf) < total:
                break
            f = bytes(self.buf[:total])
            mid = int.from_bytes(f[7:10], "little") if v2 else f[5]
            if mid not in CRC_EXTRA:
                self.unknown += 1
                del self.buf[:total]
                continue
            if crc(f[1:end], CRC_EXTRA[mid]) != int.from_bytes(f[end:end+2], "little"):
                self.bad_crc += 1
                del self.buf[0]
                continue
            del self.buf[:total]
            seq, sid, cid = (f[4], f[5], f[6]) if v2 else (f[2], f[3], f[4])
            yield "frame", (mid, seq, sid, cid, f[header:end])


class GCS:
    def __init__(self, serial, safety_confirmed):
        self.serial = serial
        self.seq = 0
        self.safety_confirmed = safety_confirmed
        self.sent = {"heartbeat": 0, "param_request_list": 0, "sensor_check": 0,
                     "disarm": 0, "arm": 0, "blocked": 0}

    def _send(self, mid, payload):
        # Validate the exact wire payload, not merely the message ID.
        heartbeat = struct.pack("<IBBBBB", 0, 6, 8, 0, 4, 3)
        disarm = struct.pack("<7fHBBB", *([0.0] * 7), 400, 1, 1, 0)
        sensor = struct.pack("<7fHBBB", 6.0, *([0.0] * 6), 31010, 1, 1, 0)
        whitelist = {(0, heartbeat): (50, "heartbeat"),
                     (21, b"\x01\x01"): (159, "param_request_list"),
                     (76, sensor): (152, "sensor_check"),
                     (76, disarm): (152, "disarm")}
        if not self.safety_confirmed or (mid, payload) not in whitelist:
            self.sent["blocked"] += 1
            raise PermissionError("Outbound safety whitelist: ARM, Force ARM and actuator commands are prohibited")
        extra, name = whitelist[(mid, payload)]
        header = bytes((len(payload), 0, 0, self.seq, 255, 190)) + mid.to_bytes(3, "little")
        frame = b"\xfd" + header + payload + struct.pack("<H", crc(header + payload, extra))
        if self.serial.write(frame) != len(frame):
            raise IOError("USB short write")
        self.sent[name] += 1
        self.seq = (self.seq + 1) % 256

    def heartbeat(self):
        self._send(0, struct.pack("<IBBBBB", 0, 6, 8, 0, 4, 3))

    def request_params(self):
        self._send(21, b"\x01\x01")

    def sensor_check(self):
        self._send(76, struct.pack("<7fHBBB", 6.0, *([0.0] * 6), 31010, 1, 1, 0))

    def emergency_disarm(self):
        self._send(76, struct.pack("<7fHBBB", *([0.0] * 7), 400, 1, 1, 0))


class ParamList:
    """One advertised parameter list, with no hardcoded parameter count."""
    def __init__(self, count, t):
        self.count, self.start, self.end = count, t, t
        self.items = {}
        self.names = {}
        self.duplicate_indices = self.duplicate_names = self.invalid = 0

    @property
    def filled(self):
        return self.count > 0 and len(self.items) == self.count

    def add(self, t, count, index, name):
        self.end = t
        if count != self.count or not count or index >= count or not name:
            self.invalid += 1
            return
        if index in self.items:
            self.duplicate_indices += 1
            if self.items[index] != name:
                self.invalid += 1
            return
        if name in self.names:
            self.duplicate_names += 1
        self.items[index] = name
        self.names[name] = index

    def summary(self):
        missing = [i for i in range(self.count) if i not in self.items]
        return {"advertised_count": self.count, "received_unique_indices": len(self.items),
                "unique_names": len(self.names), "missing_count": len(missing),
                "missing_indices": missing[:100], "missing_indices_truncated": len(missing) > 100,
                "duplicate_indices": self.duplicate_indices, "duplicate_names": self.duplicate_names,
                "invalid": self.invalid, "start_s": round(self.start, 3), "end_s": round(self.end, 3),
                "complete": self.filled and not (self.duplicate_indices or self.duplicate_names or self.invalid)
                and len(self.names) == self.count}


def gap_stats(times, start, end, limit):
    selected = [t for t in times if start <= t <= end]
    if end < start:
        return {"count": 0, "max_gap_s": None, "timeout_count": 0, "timeouts": []}
    points = [start, *selected, end]
    gaps = [(a, b) for a, b in zip(points, points[1:]) if b > a]
    timeouts = [{"from_s": round(a, 3), "to_s": round(b, 3), "gap_s": round(b-a, 4)}
                for a, b in gaps if b-a > limit]
    return {"count": len(selected), "max_gap_s": round(max((b-a for a,b in gaps), default=0), 4),
            "timeout_count": len(timeouts), "timeouts": timeouts}


class Session:
    def __init__(self, t, port, warmup, required, limit):
        self.start, self.end, self.port = t, None, port
        self.last_data_s = t
        self.warmup = t + warmup
        self.required, self.limit = required, limit
        self.parser = Parser()
        self.versions = set()
        self.hb, self.status, self.gps, self.acks = [], [], [], []
        self.sensor_reports = {k: [] for k in SENSOR_RE}
        self.sensor_malformed = 0
        self.param_lists = []
        self.last_seq = None
        self.sequence_gaps = self.sequence_missing_estimate = 0
        self.armed_count = 0
        self.states = {}
        self.last_attitude_ms = None
        self.uptime_regressions = 0
        self.boot_messages, self.watchdog, self.faults, self.status_text = [], [], [], []
        self.text_buf = bytearray()
        self.sensor_requests, self.param_requests = [], []
        self.tx = {}
        self.closed_by = None

    @property
    def bench_verified(self):
        return bool(self.versions) and all(BENCH.fullmatch(v) for v in self.versions)

    @property
    def last_armed(self):
        return self.hb[-1][1] if self.hb else None

    def safe_read_gate(self, now):
        return (self.bench_verified and self.last_armed is False and bool(self.hb) and
                now - self.hb[-1][0] <= self.limit)

    def record_text(self, t, msg, source):
        line = {"s": round(t, 3), "source": source, "text": msg}
        lower = msg.lower()
        if source == "statustext":
            if len(self.status_text) < 500:
                self.status_text.append(line)
            if msg.startswith("FW_VERSION "):
                self.versions.add(msg)
            for kind, pattern in SENSOR_RE.items():
                if msg.startswith(kind + " "):
                    match = pattern.fullmatch(msg)
                    if not match or any(x not in SENSOR_STATES for x in match.groups()):
                        self.sensor_malformed += 1
                    else:
                        self.sensor_reports[kind].append({"s": t, "states": dict(zip(("imu","baro","mag"), match.groups()))})
        elif len(self.boot_messages) < 500:
            self.boot_messages.append(line)
        if ("watchdog ile resetlendi" in lower or re.search(r"watchdog_reset=1(?:\s|$)", lower)
                or "watchdog reset" in lower or "besleme durduruldu" in lower):
            self.watchdog.append(line)
        if any(x in lower for x in ("stack overflow", "malloc failed")):
            self.faults.append(line)

    def text_feed(self, t, data):
        for b in data:
            if b in (10, 13):
                if self.text_buf:
                    self.record_text(t, self.text_buf.decode("ascii", "replace"), "boot_text")
                    self.text_buf.clear()
            elif 32 <= b < 127:
                if len(self.text_buf) < 1024:
                    self.text_buf.append(b)
            else:
                self.text_buf.clear()

    def feed(self, t, data):
        self.last_data_s = t
        for kind, value in self.parser.feed(data):
            if kind == "text":
                self.text_feed(t, value)
                continue
            mid, seq, sid, cid, p = value
            if (sid, cid) != (1, 1):
                continue
            if self.last_seq is not None and seq != (self.last_seq + 1) % 256:
                self.sequence_gaps += 1
                distance = (seq - self.last_seq - 1) % 256
                if 0 < distance < 128:
                    self.sequence_missing_estimate += distance
            self.last_seq = seq
            # MAVLink 2 trims trailing zero bytes, but heartbeat's version is nonzero.
            if mid == 0 and (len(p) < 9 or p[4] != 1 or p[8] != 3):
                self.parser.parse_errors += 1
                continue
            p = p.ljust(60, b"\0")
            if mid == 0:
                armed = bool(p[6] & 128)
                self.hb.append((t, armed))
                self.armed_count += armed
                self.states[p[7]] = self.states.get(p[7], 0) + 1
            elif mid == 1 and t >= self.warmup:
                self.status.append((t, *struct.unpack_from("<III", p)))
            elif mid == 24 and t >= self.warmup:
                self.gps.append((t, p[28], p[29]))
            elif mid == 30:
                uptime = struct.unpack_from("<I", p)[0]
                if self.last_attitude_ms is not None and 0 < (self.last_attitude_ms - uptime) % 2**32 < 2**31:
                    self.uptime_regressions += 1
                self.last_attitude_ms = uptime
            elif mid == 22:
                count, idx = struct.unpack_from("<HH", p, 4)
                name = p[8:24].split(b"\0", 1)[0].decode("ascii", "replace")
                if not self.param_lists or (idx == 0 and self.param_lists[-1].filled):
                    self.param_lists.append(ParamList(count, t))
                self.param_lists[-1].add(t, count, idx, name)
            elif mid == 77:
                command, result = struct.unpack_from("<HB", p)
                action = struct.unpack_from("<i", p, 4)[0]
                self.acks.append({"s": t, "command": command, "result": result, "action": action,
                                  "target_system": p[8], "target_component": p[9]})
            elif mid == 253:
                msg = p[1:51].split(b"\0", 1)[0].decode("utf-8", "replace")
                self.record_text(t, msg, "statustext")

    def finish(self, t, reason):
        self.end, self.closed_by = t, reason
        self.parser.finish()
        if self.text_buf:
            self.record_text(t, self.text_buf.decode("ascii", "replace"), "boot_text")
            self.text_buf.clear()

    def summary(self, mode):
        end = self.end if self.end is not None else self.start
        hb = gap_stats([t for t,_ in self.hb], self.warmup, end, self.limit)
        st = gap_stats([s[0] for s in self.status], self.warmup, end, self.limit)
        modules = {}
        for name, bits in MODULES.items():
            good = sum(all((f & bits) == bits for f in s[1:]) for s in self.status)
            modules[name] = {"samples": len(self.status), "present": sum((s[1]&bits)==bits for s in self.status),
                             "enabled": sum((s[2]&bits)==bits for s in self.status), "healthy": good,
                             "required": name in self.required,
                             "pass": bool(self.status) and good == len(self.status)}
        diagnostics = {}
        sensor_required = self.required & {"imu", "baro", "mag"}
        for kind, records in self.sensor_reports.items():
            # Offline old SIL captures report this once at boot. Live demands
            # fresh observations following the host's read-only requests.
            considered = records if mode != "LIVE" else [r for r in records if r["s"] >= self.warmup]
            diagnostics[kind] = {"observed": len(records), "measurement_samples": len(considered),
                "last": records[-1] if records else None,
                "pass": bool(considered) and all(all(r["states"][n]=="OK" for n in sensor_required) for r in considered)}
        matched = [a for a in self.acks if a["command"] == 31010 and a["action"] == 6 and
                   (a["target_system"], a["target_component"]) == (255,190)
                   and self.sensor_requests and a["s"] >= self.sensor_requests[0]]
        sensor_ack_ok = bool(self.sensor_requests)
        request_checks = []
        completed_requests = 0
        for i, requested in enumerate(self.sensor_requests):
            stop = self.sensor_requests[i+1] if i+1 < len(self.sensor_requests) else end
            reply = [a for a in matched if requested <= a["s"] <= stop]
            pair = {kind: any(requested <= r["s"] <= stop for r in records)
                    for kind, records in self.sensor_reports.items()}
            ok = bool(reply) and all(a["result"] == 0 for a in reply) and all(pair.values())
            interrupted = not ok and self.closed_by == "disconnect" and i == len(self.sensor_requests)-1 and stop-requested < 2.0 and not any(a["result"]!=0 for a in reply)
            request_checks.append({"request_s":requested,"acks":reply,"reports_received":pair,
                                   "pass":ok,"interrupted_by_disconnect":interrupted})
            if not interrupted:
                completed_requests += 1
                sensor_ack_ok &= ok
        sensor_ack_ok &= completed_requests > 0
        params = [p.summary() for p in self.param_lists]
        fresh_params = params if mode != "LIVE" else [
            p for p in params if self.param_requests and p["start_s"] >= self.param_requests[0]-0.001]
        gpsgood = sum(fix >= 3 for _,fix,_ in self.gps)
        checks = {
            "bench_version": self.bench_verified,
            "disarmed": bool(self.hb) and self.armed_count == 0,
            "heartbeat": hb["count"] >= 5 and hb["timeout_count"] == 0,
            "sys_status": st["count"] >= 5 and st["timeout_count"] == 0,
            "required_sensors": all(modules[n]["pass"] for n in self.required),
            "sensor_check": diagnostics["SENSOR_CHECK"]["pass"],
            "sensor_health": diagnostics["SENSOR_HEALTH"]["pass"],
            "sensor_messages_valid": self.sensor_malformed == 0,
            "params": bool(fresh_params) and all(p["complete"] for p in fresh_params)
                      and len({p["advertised_count"] for p in fresh_params}) == 1,
            "crc": self.parser.bad_crc == 0,
            "parse": self.parser.parse_errors == 0 and self.parser.unknown == 0
                     and (self.parser.truncated == 0 or self.closed_by == "disconnect"),
            "sequence": self.sequence_gaps == 0,
            "watchdog": not self.watchdog and self.uptime_regressions == 0,
            "no_reported_fatal": not self.faults,
            "full_duration": end >= self.warmup + 10,
        }
        if mode == "LIVE":
            checks["sensor_check_ack"] = sensor_ack_ok
            checks["parameter_request_sent"] = bool(self.param_requests)
        if "gps" in self.required:
            checks["gps_fix"] = bool(self.gps) and gpsgood == len(self.gps)
        return {"port":self.port,"start_s":round(self.start,3),"end_s":round(end,3),
                "closed_by":self.closed_by,"checks":checks,"firmware":sorted(self.versions),
                "detected_profile":EXPECTED_PROFILE if self.bench_verified else "UNKNOWN_OR_MISMATCH",
                "heartbeat":hb,"sys_status":st,"heartbeat_states":self.states,"armed_heartbeats":self.armed_count,
                "bad_crc":self.parser.bad_crc,"parse_errors":self.parser.parse_errors,
                "unknown_messages":self.parser.unknown,"truncated_frames":self.parser.truncated,
                "sequence_gaps":self.sequence_gaps,"sequence_missing_estimate":self.sequence_missing_estimate,
                "parameter_lists":params,"modules":modules,"sensor_diagnostics":diagnostics,
                "sensor_malformed":self.sensor_malformed,"sensor_check_requests_s":self.sensor_requests,
                "sensor_check_acks":matched,"sensor_request_results":request_checks,"parameter_requests_s":self.param_requests,
                "gps":{"samples":len(self.gps),"fix_3d_or_better":gpsgood,
                       "last":{"fix_type":self.gps[-1][1],"satellites":self.gps[-1][2]} if self.gps else None},
                "watchdog":{"status":"REPORTED" if self.watchdog else "NOT_OBSERVED",
                            "messages":self.watchdog,"uptime_regressions":self.uptime_regressions,
                            "reason": "firmware_reported" if self.watchdog else "not_reported",
                            "boot_text_observed":bool(self.boot_messages),
                            "boot_banner_observed":any("AeroPico FC" in b["text"] or "[BOOT]" in b["text"] or "BOOT DETECTION" in b["text"] for b in self.boot_messages),
                            "note":"No reset report is not proof that no reset occurred."},
                "fatal_messages":self.faults,"status_text":self.status_text,"boot_text":self.boot_messages,
                "tx":self.tx}


class Monitor:
    def __init__(self, args):
        self.args = args
        self.sessions = []
        self.disconnects = []
        self.emergencies = []
        self.identity = None
        self.start_utc = timestamp()

    def open(self, t, port):
        s = Session(t, port, self.args.warmup, set(self.args.require), self.args.max_gap)
        self.sessions.append(s)
        return s

    def report(self, elapsed, mode, error):
        reports = [s.summary(mode) for s in self.sessions]
        heartbeats = [t for s in self.sessions for t,_ in s.hb]
        global_gap = max((b-a for a,b in zip(heartbeats,heartbeats[1:])),default=0)
        max_connected = max((r["heartbeat"]["max_gap_s"] or 0 for r in reports),default=0)
        recoveries = all(d.get("reconnected_s") is not None and
                         d["reconnected_s"]-d["at_s"] <= self.args.reconnect_timeout for d in self.disconnects)
        physical_observed = any(d.get("observed_absent") for d in self.disconnects)
        reconnect_ok = (len(reports)>=2 and bool(self.disconnects) and recoveries and
                        (mode != "LIVE" or physical_observed)) if self.args.expect_reconnect else not self.disconnects
        advertised={p["advertised_count"] for r in reports for p in r["parameter_lists"] if p["complete"]}
        checks = {"all_sessions": bool(reports) and all(all(r["checks"].values()) for r in reports),
                  "parameter_count_consistent_across_sessions":len(advertised)==1,
                  "unexpected_arm": not self.emergencies and all(r["armed_heartbeats"]==0 for r in reports),
                  "reconnect":reconnect_ok,"no_io_error":error is None,
                  "arm_commands_never_sent":all(r["tx"].get("arm",0)==0 for r in reports)}
        if mode=="LIVE":
            checks["full_test_duration"] = elapsed >= self.args.seconds-0.1
        return {"tool_version":VERSION,"mode":mode,"result":("BENCH_PASS" if mode=="LIVE" else "REPLAY_PASS")
                if all(checks.values()) else "FAIL","checks":checks,"started_utc":self.start_utc,
                "finished_utc":timestamp(),"port":self.args.port,"expected_firmware":EXPECTED_VERSION,
                "expected_profile":EXPECTED_PROFILE,"device_identity":self.identity,
                "duration_s":round(elapsed,3),"warmup_s_per_session":self.args.warmup,
                "heartbeat_timeout_threshold_s":self.args.max_gap,"heartbeat_max_connected_gap_s":max_connected,
                "heartbeat_max_observed_gap_including_usb_outages_s":round(global_gap,4),
                "heartbeat_timeouts_connected":sum(r["heartbeat"]["timeout_count"] for r in reports),
                "bad_crc":sum(r["bad_crc"] for r in reports),"parse_errors":sum(r["parse_errors"] for r in reports),
                "sequence_gaps":sum(r["sequence_gaps"] for r in reports),
                "unknown_messages":sum(r["unknown_messages"] for r in reports),
                "truncated_frames":sum(r["truncated_frames"] for r in reports),
                "disconnects":self.disconnects,"expect_reconnect":self.args.expect_reconnect,
                "physical_disconnect_observed":physical_observed if mode=="LIVE" else None,
                "emergencies":self.emergencies,"sessions":reports,"error":error,
                "scope":"Bench communication/diagnostics only. No ARM or force; no physical actuator, PWM jitter, DMA timing, full flight HIL, or flight verified."}


def replay(path, mon):
    elapsed = 0
    session = mon.open(0, "SIL capture")
    with path.open("rb") as f:
        while header := f.read(6):
            if len(header)!=6:
                raise ValueError("Incomplete capture header")
            ms,n = struct.unpack("<IH",header)
            if ms/1000 < elapsed:
                raise ValueError("Nonmonotonic capture")
            elapsed = ms/1000
            buf=f.read(n)
            if len(buf)!=n:
                raise ValueError("Incomplete capture record")
            if not n:
                if session is None:
                    raise ValueError("Repeated disconnect marker")
                session.finish(elapsed,"disconnect")
                mon.disconnects.append({"at_s":elapsed,"reason":"SIL capture marker","observed_absent":False})
                session=None
            else:
                if session is None:
                    mon.disconnects[-1]["reconnected_s"]=elapsed
                    session=mon.open(elapsed,"SIL capture")
                session.feed(elapsed,buf)
    if session is not None:
        session.finish(elapsed,"end")
    return elapsed


def port_identity(info):
    if info is None:
        return None
    return {"device":info.device,"vid":info.vid,"pid":info.pid,
            "serial_number":info.serial_number,"location":info.location}


def matching_ports(identity, ports):
    """Never reconnect to an arbitrary other serial device."""
    if not identity or identity["vid"] is None or identity["pid"] is None:
        return []
    candidates=[]
    for p in ports:
        if (p.vid,p.pid)!=(identity["vid"],identity["pid"]):
            continue
        if identity["serial_number"]:
            if p.serial_number==identity["serial_number"]:
                candidates.append(p.device)
        elif identity["location"] and p.location==identity["location"]:
            candidates.append(p.device)
    return candidates


def match_port(identity, ports):
    candidates=matching_ports(identity,ports)
    return candidates[0] if len(candidates)==1 else None


def record_raw(raw, t, chunk):
    if not chunk:
        raw.write(struct.pack("<IH",int(t*1000),0))
    else:
        for i in range(0,len(chunk),65535):
            part=chunk[i:i+65535]
            raw.write(struct.pack("<IH",int(t*1000),len(part))+part)


def emergency_disarm(ser,gcs,session,mon,raw,start,detected):
    """Ordinary DISARM only; require matching ACK and later disarmed heartbeat."""
    event={"detected_s":detected,"attempts":[],"confirmed":False,"acknowledged":False}
    mon.emergencies.append(event)
    print("UNEXPECTED ARM: sending ordinary DISARM; test will FAIL.",file=sys.stderr,flush=True)
    deadline=time.monotonic()+6
    next_send=0
    while time.monotonic()<deadline:
        t=time.monotonic()-start
        if t>=next_send and len(event["attempts"])<3 and not event["confirmed"]:
            gcs.emergency_disarm()
            event["attempts"].append(t)
            next_send=t+1
        chunk=ser.read(ser.in_waiting or 1)
        t=time.monotonic()-start
        if chunk:
            record_raw(raw,t,chunk)
            session.feed(t,chunk)
        after=[(at,armed) for at,armed in session.hb if event["attempts"] and at>event["attempts"][0]]
        event["acknowledged"]=any(a["command"]==400 and a["result"]==0 and a["action"]==2 and
            (a["target_system"],a["target_component"])==(255,190) and a["s"]>=event["attempts"][0]
            for a in session.acks) if event["attempts"] else False
        event["confirmed"]=bool(len(after)>=2 and all(not armed for _,armed in after[-2:]) and event["acknowledged"])
        if event["confirmed"]:
            event["confirmed_s"]=t
            break
    print("DISARM confirmed" if event["confirmed"] else "DISARM NOT CONFIRMED; keep actuators isolated",file=sys.stderr)


def live(args,mon,raw_path):
    import serial
    from serial.tools import list_ports
    start=time.monotonic()
    clock=lambda:time.monotonic()-start
    ports=list(list_ports.comports())
    initial=next((p for p in ports if p.device.casefold()==args.port.casefold()),None)
    mon.identity=port_identity(initial)
    if args.expect_reconnect and (not mon.identity or not (mon.identity["serial_number"] or mon.identity["location"])
                                  or mon.identity["vid"] is None or mon.identity["pid"] is None):
        raise RuntimeError("USB identity unavailable: reconnect cannot safely identify the same board.")
    port=args.port
    with raw_path.open("xb") as raw:
        while clock()<args.seconds:
            ser=None
            session=None
            gcs=None
            disconnected=False
            absence=False
            why=None
            try:
                ser=serial.Serial(port,115200,timeout=0.1,write_timeout=1)
                session=mon.open(clock(),port)
                gcs=GCS(ser,args.actuators_disconnected)
                if mon.disconnects and "reconnected_s" not in mon.disconnects[-1]:
                    mon.disconnects[-1]["reconnected_s"]=clock()
                    mon.disconnects[-1]["new_port"]=port
                    print(f"USB reopened: {port}; verifying RC6 again",flush=True)
                next_hb=next_poll=0
                next_sensor=session.warmup
                while clock()<args.seconds:
                    chunk=ser.read(ser.in_waiting or 1)
                    now=clock()
                    if chunk:
                        record_raw(raw,now,chunk)
                        session.feed(now,chunk)
                    if session.armed_count:
                        emergency_disarm(ser,gcs,session,mon,raw,start,now)
                        raise RuntimeError("Unexpected ARM; test aborted even if DISARM succeeded.")
                    if session.versions and not session.bench_verified:
                        raise RuntimeError("Wrong firmware: RC6 bench required.")
                    if now>=next_hb:
                        gcs.heartbeat()
                        next_hb=now+1
                    if now>=session.warmup and session.safe_read_gate(now):
                        if not session.param_requests:
                            gcs.request_params()
                            session.param_requests.append(now)
                        if now>=next_sensor and now+2 < args.seconds:
                            gcs.sensor_check()
                            session.sensor_requests.append(now)
                            next_sensor=now+5
                    if now>=session.warmup+10 and not session.bench_verified:
                        raise RuntimeError("RC6 bench firmware version not verified.")
                    if now>=next_poll and mon.identity and (mon.identity["serial_number"] or mon.identity["location"]) and mon.identity["vid"] is not None and mon.identity["pid"] is not None:
                        candidates=matching_ports(mon.identity,list(list_ports.comports()))
                        if len(candidates)!=1 or candidates[0].casefold()!=port.casefold():
                            disconnected=True
                            absence=not candidates
                            why="USB device disappeared or port changed"
                            break
                        next_poll=now+0.5
            except (serial.SerialException,OSError) as e:
                disconnected=True
                why=str(e)
            finally:
                if session is not None:
                    if gcs is not None:
                        session.tx=dict(gcs.sent)
                    # In a normal stop, drain a short partial frame without
                    # sending anything so a boundary cut is not misreported.
                    if not disconnected and ser is not None and session.parser.buf and not session.armed_count:
                        try:
                            until=time.monotonic()+0.25
                            while session.parser.buf and time.monotonic()<until:
                                chunk=ser.read(ser.in_waiting or 1)
                                if chunk:
                                    t=clock()
                                    record_raw(raw,t,chunk)
                                    session.feed(t,chunk)
                                    if session.armed_count and not mon.emergencies:
                                        emergency_disarm(ser,gcs,session,mon,raw,start,t)
                                        break
                        except serial.SerialException:
                            disconnected=True
                            why="USB disconnected while closing"
                    if gcs is not None:
                        session.tx=dict(gcs.sent)
                    session.finish(clock(),"disconnect" if disconnected else "end")
                if ser is not None:
                    ser.close()
            if not disconnected:
                break
            at=clock()
            if session is None and mon.disconnects and "reconnected_s" not in mon.disconnects[-1]:
                event=mon.disconnects[-1]
                event.setdefault("reopen_errors",[]).append({"s":at,"error":why})
                event["observed_absent"] |= absence
            else:
                if session is not None:
                    record_raw(raw,at,b"")
                event={"at_s":at,"reason":why,"observed_absent":absence,"old_port":port}
                mon.disconnects.append(event)
            print(f"USB interruption: {why}; waiting for same device",flush=True)
            if mon.emergencies:
                raise RuntimeError("USB interrupted during emergency DISARM; state unconfirmed.")
            if not args.expect_reconnect:
                raise RuntimeError("Unexpected USB interruption; use --expect-reconnect for a planned test.")
            deadline=min(args.seconds,event["at_s"]+args.reconnect_timeout)
            # Reopen only a uniquely matched device. An absent observation is
            # recorded separately from a serial driver exception.
            while clock()<deadline:
                candidates=matching_ports(mon.identity,list(list_ports.comports()))
                if not candidates:
                    event["observed_absent"]=True
                if len(candidates)==1:
                    port=candidates[0]
                    time.sleep(0.3)
                    break
                time.sleep(0.2)
            else:
                raise RuntimeError("Same USB device did not return within reconnect timeout.")
        return clock()


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    src=ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--port",help="Pico 2 USB port; RC6 pico_bench only")
    src.add_argument("--replay",type=Path,help="Existing SIL/raw capture; never physical proof")
    ap.add_argument("--seconds",type=float,default=60)
    ap.add_argument("--warmup",type=float,default=10)
    ap.add_argument("--max-gap",type=float,default=2.5,help="Connected heartbeat timeout, seconds")
    ap.add_argument("--require",nargs="+",choices=MODULES,default=["imu"])
    ap.add_argument("--out",type=Path,default=Path("hil_bench_result.json"))
    ap.add_argument("--expect-reconnect",action="store_true",help="Require physical unplug/replug of the same USB device")
    ap.add_argument("--reconnect-timeout",type=float,default=30)
    ap.add_argument("--actuators-disconnected",action="store_true",help="Confirm motors, ESC, servos and propeller physically disconnected")
    args=ap.parse_args()
    if (args.warmup<0 or args.seconds<args.warmup+10 or args.max_gap<=0 or
        args.reconnect_timeout<=0 or not all(map(math.isfinite,
            [args.warmup,args.seconds,args.max_gap,args.reconnect_timeout]))):
        ap.error("Invalid timing")
    if args.port and not args.actuators_disconnected:
        ap.error("Physically disconnect actuators and propeller, use pico_bench, then add --actuators-disconnected.")
    if args.port and args.expect_reconnect and args.seconds < 2*(args.warmup+10)+5:
        ap.error("Allow enough time for two measured sessions: increase --seconds.")
    raw_path=args.out.with_suffix(".bin")
    if args.out.exists() or (args.port and raw_path.exists()):
        ap.error("Output already exists; select a new --out filename.")
    mon=Monitor(args)
    start=time.monotonic()
    elapsed=0
    error=None
    mode="LIVE" if args.port else "SIL_REPLAY_ONLY"
    try:
        elapsed=live(args,mon,raw_path) if args.port else replay(args.replay,mon)
    except (Exception,KeyboardInterrupt) as e:
        error=str(e) or type(e).__name__
        elapsed=max(time.monotonic()-start,max((max(s.end or 0,s.last_data_s) for s in mon.sessions),default=0))
        for s in mon.sessions:
            if s.end is None:
                s.finish(elapsed,"error")
    result=mon.report(elapsed,mode,error)
    try:
        with args.out.open("x",encoding="utf-8") as f:
            json.dump(result,f,indent=2,ensure_ascii=False)
            f.write("\n")
    except OSError as e:
        print(f"Cannot write report: {e}",file=sys.stderr)
        return 2
    print(result["mode"],result["result"])
    for name,ok in result["checks"].items():
        print(f"{'PASS' if ok else 'FAIL'} {name}")
    for i,s in enumerate(result["sessions"],1):
        print(f"Session {i}: {s['port']}")
        for name,ok in s["checks"].items():
            print(f"  {'PASS' if ok else 'FAIL'} {name}")
    print("Report:",args.out)
    if args.port and raw_path.exists():
        print("Raw capture:",raw_path)
    return 0 if all(result["checks"].values()) else 1


if __name__=="__main__":
    sys.exit(main())
