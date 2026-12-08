"""Minimal MAVLink v2 framing for the demo tools: HEARTBEAT and ATTITUDE only.

Written for this project; standard library only.
"""
import struct

MAGIC_V2 = 0xFD
# message id -> (crc_extra, struct format of the payload in wire order)
MESSAGES = {
    0: (50, "<IBBBBB"),        # HEARTBEAT: custom_mode, type, autopilot, base_mode, system_status, mavlink_version
    30: (39, "<Iffffff"),      # ATTITUDE: time_boot_ms, roll, pitch, yaw, rollspeed, pitchspeed, yawspeed
}
NAMES = {0: "HEARTBEAT", 30: "ATTITUDE"}


def x25(data, crc=0xFFFF):
    for b in data:
        tmp = b ^ (crc & 0xFF)
        tmp = (tmp ^ (tmp << 4)) & 0xFF
        crc = ((crc >> 8) ^ (tmp << 8) ^ (tmp << 3) ^ (tmp >> 4)) & 0xFFFF
    return crc


def pack(msgid, seq, sysid, compid, *fields):
    crc_extra, fmt = MESSAGES[msgid]
    payload = struct.pack(fmt, *fields)
    # MAVLink 2 drops trailing zero bytes of the payload (at least one byte stays)
    n = len(payload)
    while n > 1 and payload[n - 1] == 0:
        n -= 1
    payload = payload[:n]
    header = struct.pack("<BBBBBB", len(payload), 0, 0, seq & 0xFF, sysid, compid) + struct.pack("<I", msgid)[:3]
    crc = x25(bytes([crc_extra]), x25(header + payload))
    return bytes([MAGIC_V2]) + header + payload + struct.pack("<H", crc)


class Parser:
    """Feeds bytes, yields (msgid, seq, sysid, compid, payload) for frames whose CRC checks."""

    def __init__(self):
        self.buf = bytearray()
        self.bad_crc = 0
        self.unknown = 0

    def feed(self, data):
        self.buf += data
        out = []
        while True:
            i = self.buf.find(bytes([MAGIC_V2]))
            if i < 0:
                self.buf.clear()
                return out
            del self.buf[:i]
            if len(self.buf) < 10:
                return out
            plen = self.buf[1]
            total = 10 + plen + 2 + (13 if self.buf[2] & 0x01 else 0)
            if len(self.buf) < total:
                return out
            frame = bytes(self.buf[:total])
            msgid = frame[7] | frame[8] << 8 | frame[9] << 16
            if msgid not in MESSAGES:
                self.unknown += 1
                del self.buf[:total]
                continue
            crc = x25(bytes([MESSAGES[msgid][0]]), x25(frame[1:10 + plen]))
            if crc != struct.unpack("<H", frame[10 + plen:12 + plen])[0]:
                self.bad_crc += 1
                del self.buf[:1]
                continue
            del self.buf[:total]
            out.append((msgid, frame[4], frame[5], frame[6], frame[10:10 + plen]))
