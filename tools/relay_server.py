#!/usr/bin/env python3
"""Standalone SU v1 UDP Lobby & Relay Server for TomodachiLife-recomp.

Compatible with runtime/net_relay.c and runtime/net_minilobby.c ("SU" proto 1):
  JOIN (1) -> WELCOME (2) / REJECT (3)
  PING (4) -> PONG (5)
  DATA (6) / BCAST (14) -> unicast/broadcast & LDN port 65511 room management
  LEAVE (7)
  LIST (8) -> LISTING (9) + LIST_END (10)
  PEERS (11)
  ROOMS (17) -> ROOM_INFO (18) + ROOMS_END (19)

Default port: UDP 39500. Pure Python 3 stdlib (zero external dependencies).
"""
import argparse
import ipaddress
import secrets
import signal
import socket
import struct
import sys
import time
from typing import Dict, List, Optional, Tuple

PROTO = 1
T_JOIN = 1
T_WELCOME = 2
T_REJECT = 3
T_PING = 4
T_PONG = 5
T_DATA = 6
T_LEAVE = 7
T_LIST = 8
T_LISTING = 9
T_LIST_END = 10
T_PEERS = 11
T_BCAST = 14
T_ROOMS = 17
T_ROOM_INFO = 18
T_ROOMS_END = 19

ML_M_ADVERTISE = 1
ML_M_JOIN = 2
ML_M_LEAVE = 6
ML_M_GONE = 7

SUBNET_BASE = 0x0A0D0000
BCAST_SUBNET = 0x0A0DFFFF
BCAST_GLOBAL = 0xFFFFFFFF
LDN_PORT = 65511
NI_SIZE = 0x480
NI_SESSION = 0x10
NI_POLICY = 0x62
NI_NODE_MAX = 0x66
NI_NODE_COUNT = 0x67
NI_NODES = 0x68
NODE_LEN = 0x40
JOIN_MIN_LEN = 4 + 8 + 32 + 32 + 40 + 4 + 2 + 1  # 123
CLIENT_TIMEOUT = 10.0
ROOM_TIMEOUT = 10.0
LISTED_FOR = 4.0


def hdr(kind: int) -> bytes:
    return bytes((ord("S"), ord("U"), PROTO, kind))


def cstr(raw: bytes) -> str:
    nul = raw.find(0)
    if nul >= 0:
        raw = raw[:nul]
    return raw.decode("utf-8", errors="replace")


def pstr(text: str, length: int) -> bytes:
    b = text.encode("utf-8", errors="replace")[:length]
    return b + b"\x00" * (length - len(b))


def vip_str(ip: int) -> str:
    return f"{(ip >> 24) & 255}.{(ip >> 16) & 255}.{(ip >> 8) & 255}.{ip & 255}"


def is_bcast(dst: int) -> bool:
    return dst in (BCAST_SUBNET, BCAST_GLOBAL)


class Client:
    def __init__(self, addr: Tuple[str, int], vip: int, nonce: bytes, code: str, name: str, build: str, lan_ip: int, lan_port: int, direct: int, now: float):
        self.addr = addr
        self.ip = vip
        self.nonce = nonce
        self.code = code
        self.name = name or "Player"
        self.build = build
        self.lan_ip = lan_ip
        self.lan_port = lan_port
        self.direct = direct
        self.cookie = secrets.randbits(64) or 1
        self.seen = now
        self.mods = b""
        self.claim: Optional[bytes] = None
        self.peers_version = 1

    def same_part(self, other: "Client") -> bool:
        return self.code == other.code and self.build == other.build


class Room:
    def __init__(self, owner: Client, session: bytes, info: bytes, nodes: List[int], now: float):
        self.owner = owner
        self.session = session
        self.info = info
        self.nodes = nodes  # non-owner station virtual IPs
        self.created = now
        self.updated = now
        self.pairs: Dict[Tuple[int, int], int] = {}

    def member_ips(self) -> List[int]:
        return [self.owner.ip] + self.nodes

    def has_node(self, vip: int) -> bool:
        return vip == self.owner.ip or vip in self.nodes

    def pair_secret(self, a: int, b: int) -> int:
        key = (min(a, b), max(a, b))
        if key not in self.pairs:
            self.pairs[key] = secrets.randbits(64) or 1
        return self.pairs[key]

    def is_open(self) -> bool:
        return self.info[NI_POLICY] != 1 and self.info[NI_NODE_COUNT] < self.info[NI_NODE_MAX]


class RelayServer:
    def __init__(self, host: str, port: int, verbose: bool = False):
        self.host = host
        self.port = port
        self.verbose = verbose
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        if sys.platform == "win32" and hasattr(socket, "SIO_UDP_CONNRESET"):
            try:
                self.sock.ioctl(socket.SIO_UDP_CONNRESET, False)
            except OSError:
                pass
        self.sock.bind((host, port))
        self.sock.settimeout(0.5)
        self.actual_port = self.sock.getsockname()[1]

        self.clients_by_addr: Dict[Tuple[str, int], Client] = {}
        self.clients_by_ip: Dict[int, Client] = {}
        self.rooms_by_session: Dict[bytes, Room] = {}
        self.next_host_num = 2
        self.running = True

    def log(self, msg: str) -> None:
        if self.verbose:
            print(f"[relay] {msg}", flush=True)

    def send(self, pkt: bytes, addr: Tuple[str, int]) -> None:
        try:
            self.sock.sendto(pkt, addr)
        except OSError:
            pass

    def alloc_vip(self) -> Optional[int]:
        for _ in range(65000):
            cand = SUBNET_BASE | self.next_host_num
            self.next_host_num = 2 if self.next_host_num >= 65530 else self.next_host_num + 1
            if cand not in self.clients_by_ip:
                return cand
        return None

    def room_of(self, c: Client) -> Optional[Room]:
        for r in self.rooms_by_session.values():
            if r.has_node(c.ip):
                return r
        return None

    def members_of(self, r: Room) -> List[Client]:
        out: List[Client] = []
        for ip in r.member_ips():
            m = self.clients_by_ip.get(ip)
            if m:
                out.append(m)
        return out

    def close_room(self, r: Room, reason: str) -> None:
        if r.session in self.rooms_by_session:
            self.rooms_by_session.pop(r.session, None)
            self.log(f"room of {r.owner.name} closed ({reason})")

    def drop_client(self, c: Client, reason: str) -> None:
        r_own = self.rooms_by_session.get(c.claim) if False else None
        for r in list(self.rooms_by_session.values()):
            if r.owner is c:
                self.close_room(r, reason)
        if c.claim and c.claim in self.rooms_by_session:
            r = self.rooms_by_session[c.claim]
            if r.has_node(c.ip):
                pkt = hdr(T_DATA) + struct.pack("!IIHH", c.ip, r.owner.ip, LDN_PORT, LDN_PORT) + b"L" + bytes((ML_M_LEAVE, 0, 0)) + r.session
                self.send(pkt, r.owner.addr)
        self.clients_by_addr.pop(c.addr, None)
        self.clients_by_ip.pop(c.ip, None)
        self.log(f"{c.name} ({vip_str(c.ip)}) left: {reason}")

    def send_peers(self, c: Client) -> None:
        if not c.direct:
            return
        r = self.room_of(c)
        entries: List[bytes] = []
        if r:
            for m in self.members_of(r):
                if m is c or not m.direct or not m.same_part(c):
                    continue
                pub_ip = int(ipaddress.IPv4Address(m.addr[0]))
                sec = r.pair_secret(c.ip, m.ip)
                entries.append(struct.pack("!I", m.ip) + pstr(m.name, 32) + struct.pack("!IH", pub_ip, m.addr[1]) + struct.pack("!IHQ", m.lan_ip, m.lan_port, sec))
                if len(entries) >= 7:
                    break
        pkt = hdr(T_PEERS) + struct.pack("!IB", c.peers_version, len(entries)) + b"".join(entries)
        c.peers_version += 1
        self.send(pkt, c.addr)

    def parse_room_nodes(self, info: bytes, owner_ip: int) -> Optional[List[int]]:
        if len(info) < NI_SIZE:
            return None
        count = info[NI_NODE_COUNT]
        most = info[NI_NODE_MAX]
        if not (1 <= count <= most <= 8):
            return None
        ips: List[int] = []
        for i in range(8):
            off = NI_NODES + NODE_LEN * i
            if info[off + 0xB] == 0:
                if i == 0:
                    return None
                continue
            ip = struct.unpack_from("<I", info, off)[0]
            if (ip & 0xFFFF0000) != SUBNET_BASE or (i == 0 and ip != owner_ip) or ip in ips:
                return None
            ips.append(ip)
        return ips[1:]

    def on_join(self, data: bytes, addr: Tuple[str, int], now: float) -> None:
        if len(data) < JOIN_MIN_LEN:
            return
        nonce = data[4:12]
        code = cstr(data[12:44]) or "public"
        name = cstr(data[44:76]) or "Player"
        build = cstr(data[76:116])
        lan_ip, lan_port, flags = struct.unpack_from("!IHB", data, 116)
        direct = flags & 1

        c = self.clients_by_addr.get(addr)
        if c and c.nonce != nonce:
            self.drop_client(c, "restarted")
            c = None
        if not c:
            for o in self.clients_by_addr.values():
                if o.nonce == nonce and o.code == code and o.build == build:
                    self.clients_by_addr.pop(o.addr, None)
                    o.addr = addr
                    self.clients_by_addr[addr] = o
                    c = o
                    break
        if not c:
            vip = self.alloc_vip()
            if vip is None:
                self.send(hdr(T_REJECT) + nonce + pstr("Lobby full", 64), addr)
                return
            c = Client(addr, vip, nonce, code, name, build, lan_ip, lan_port, direct, now)
            self.clients_by_addr[addr] = c
            self.clients_by_ip[vip] = c
            self.log(f"{c.name} joined code='{c.code}' build='{c.build}' -> {vip_str(vip)} from {addr[0]}:{addr[1]}")
        c.seen = now
        c.lan_ip = lan_ip
        c.lan_port = lan_port
        c.direct = direct

        if len(data) > JOIN_MIN_LEN + 2 and data[JOIN_MIN_LEN:JOIN_MIN_LEN + 2] == b"MS":
            m = data[JOIN_MIN_LEN + 2:]
            if m and m[0] <= 32:
                o = 1
                ok = True
                for _ in range(m[0]):
                    if o + 5 > len(m) or m[o + 4] > 31 or o + 5 + m[o + 4] > len(m):
                        ok = False
                        break
                    o += 5 + m[o + 4]
                c.mods = bytes(m[:o]) if ok else b""

        pkt = hdr(T_WELCOME) + nonce + struct.pack("!IQ", c.ip, c.cookie)
        self.send(pkt, addr)

    def on_advertise(self, c: Client, full_pkt: bytes, info: bytes, now: float) -> None:
        nodes = self.parse_room_nodes(info, c.ip)
        if nodes is None:
            return
        session = bytes(info[NI_SESSION:NI_SESSION + 16])
        r = self.rooms_by_session.get(session)
        if r and r.owner is not c:
            return
        if not r:
            for existing in list(self.rooms_by_session.values()):
                if existing.owner is c:
                    self.close_room(existing, "replaced")
            c.claim = None
            r = Room(c, session, bytes(info[:NI_SIZE]), nodes, now)
            self.rooms_by_session[session] = r
            self.log(f"{c.name} opened room (max {info[NI_NODE_MAX]})")
        before = self.members_of(r)
        changed = set(nodes) != set(r.nodes)
        r.info = bytes(info[:NI_SIZE])
        r.nodes = nodes
        r.updated = now
        after = self.members_of(r)
        if changed:
            for m in after:
                self.send_peers(m)
            for m in before:
                if m not in after:
                    self.send_peers(m)
        seen = set()
        for m in before + after:
            if m is not c and m.ip not in seen:
                seen.add(m.ip)
                self.send(full_pkt, m.addr)

    def on_ldn(self, c: Client, full_pkt: bytes, dst: int, sport: int, dport: int, payload: bytes, now: float) -> None:
        if sport != LDN_PORT or dport != LDN_PORT or len(payload) < 4 or payload[0] != ord("L"):
            return
        kind = payload[1]
        body = payload[4:]
        if is_bcast(dst):
            if kind == ML_M_ADVERTISE and len(body) >= NI_SIZE:
                self.on_advertise(c, full_pkt, body, now)
            elif kind == ML_M_GONE and len(body) >= 16:
                r = self.rooms_by_session.get(body[:16])
                if r and r.owner is c:
                    self.close_room(r, "host closed")
            return
        b = self.clients_by_ip.get(dst)
        if not b or b is c or not b.same_part(c):
            return
        if kind == ML_M_JOIN and len(body) >= 16:
            r = self.rooms_by_session.get(body[:16])
            if not r or r.owner is not b:
                return
            for existing in list(self.rooms_by_session.values()):
                if existing.owner is c:
                    self.close_room(existing, "joining another")
            c.claim = r.session
        elif kind == ML_M_LEAVE:
            r = self.rooms_by_session.get(c.claim) if c.claim else None
            if r and r.owner is b:
                c.claim = None
                self.send(full_pkt, b.addr)
                self.send_peers(c)
                return
        self.send(full_pkt, b.addr)

    def on_data(self, c: Client, body: bytes, skip: Tuple[int, ...], now: float) -> None:
        if len(body) < 12:
            return
        src, dst, sport, dport = struct.unpack_from("!IIHH", body, 0)
        if src != c.ip:
            return
        full_pkt = hdr(T_DATA) + body
        if sport == LDN_PORT or dport == LDN_PORT:
            self.on_ldn(c, full_pkt, dst, sport, dport, body[12:], now)
            return

        r = self.room_of(c)
        if r:
            targets = [m for m in self.members_of(r) if m is not c and m.ip not in skip]
        else:
            # Direct relay fallback for peers sharing the same (code, build)
            targets = [m for m in self.clients_by_ip.values() if m is not c and m.same_part(c) and m.ip not in skip]
        for m in targets:
            if is_bcast(dst) or m.ip == dst:
                self.send(full_pkt, m.addr)

    def select_rooms(self, c: Client, now: float, other: int, with_own: int, cap: int) -> List[Room]:
        sel: List[Tuple[Tuple[int, int, float], Room]] = []
        for r in self.rooms_by_session.values():
            if (r.owner is c and not with_own) or (now - r.updated) > LISTED_FOR:
                continue
            if other:
                if r.owner.code != c.code:
                    continue
            elif not r.owner.same_part(c):
                continue
            rank = (0 if r.owner.same_part(c) else 10000) + (0 if r.is_open() else 1000) - r.info[NI_NODE_COUNT]
            sel.append(((rank, -len(r.nodes), r.created), r))
        sel.sort(key=lambda item: item[0])
        return [r for _, r in sel[:cap]]

    def on_list(self, c: Client, seq: bytes, other: int, now: float) -> None:
        rooms = self.select_rooms(c, now, other, 0, 24)
        for r in rooms:
            pkt = hdr(T_LISTING) + seq + struct.pack("!I", r.owner.ip) + r.info
            if other:
                pkt += pstr(r.owner.build, 40)
            self.send(pkt, c.addr)
        self.send(hdr(T_LIST_END) + seq + bytes((len(rooms),)), c.addr)

    def on_rooms(self, c: Client, seq: bytes, now: float) -> None:
        rooms = self.select_rooms(c, now, 1, 1, 32)
        for r in rooms:
            flags = (1 if r.is_open() else 0) | (2 if r.owner is c else 0) | (4 if r.owner.mods else 0)
            mods_blk = r.owner.mods if r.owner.mods else b"\x00"
            pkt = (
                hdr(T_ROOM_INFO)
                + seq
                + struct.pack("!IBBB", r.owner.ip, r.info[NI_NODE_COUNT], r.info[NI_NODE_MAX], flags)
                + pstr(r.owner.name, 32)
                + pstr(r.owner.build, 40)
                + mods_blk
            )
            self.send(pkt, c.addr)
        self.send(hdr(T_ROOMS_END) + seq + bytes((len(rooms),)), c.addr)

    def handle_packet(self, data: bytes, addr: Tuple[str, int], now: float) -> None:
        if len(data) < 4 or data[:3] != b"SU\x01":
            return
        kind = data[3]
        if kind == T_JOIN:
            self.on_join(data, addr, now)
            return
        c = self.clients_by_addr.get(addr)
        if not c:
            return
        c.seen = now
        if len(data) < 12:
            return

        if kind == T_BCAST and len(data) >= 5:
            excl_n = data[4]
            body_off = 5 + 4 * excl_n
            if len(data) < body_off + 12:
                return
            skips = tuple(struct.unpack_from("!I", data, 5 + 4 * i)[0] for i in range(excl_n))
            self.on_data(c, data[body_off:], skips, now)
            return

        if kind == T_DATA and len(data) >= 16:
            self.on_data(c, data[4:], (), now)
            return

        cookie = struct.unpack_from("!Q", data, 4)[0]
        if cookie != c.cookie:
            return

        if kind == T_PING and len(data) >= 20:
            players = sum(1 for o in self.clients_by_ip.values() if o.same_part(c))
            rooms = sum(1 for r in self.rooms_by_session.values() if r.owner.same_part(c))
            code_players = sum(1 for o in self.clients_by_ip.values() if o.code == c.code)
            pkt = hdr(T_PONG) + data[12:20] + struct.pack("!HHHH", players, rooms, 0, code_players)
            self.send(pkt, addr)
        elif kind == T_LEAVE:
            self.drop_client(c, "leave packet")
        elif kind == T_LIST and len(data) >= 16:
            other = 1 if (len(data) >= 17 and (data[16] & 1)) else 0
            self.on_list(c, data[12:16], other, now)
        elif kind == T_ROOMS and len(data) >= 16:
            self.on_rooms(c, data[12:16], now)

    def prune(self, now: float) -> None:
        for r in list(self.rooms_by_session.values()):
            if (now - r.updated) > ROOM_TIMEOUT:
                self.close_room(r, "timed out")
        for c in list(self.clients_by_ip.values()):
            if (now - c.seen) > CLIENT_TIMEOUT:
                self.drop_client(c, "timed out")

    def serve_forever(self) -> None:
        print(f"TomodachiLife Relay Server (SU v1) in ascolto su UDP {self.host}:{self.actual_port}", flush=True)
        last_prune = time.monotonic()
        try:
            while self.running:
                try:
                    data, addr = self.sock.recvfrom(4096)
                    self.handle_packet(data, addr, time.monotonic())
                except socket.timeout:
                    pass
                now = time.monotonic()
                if now - last_prune >= 1.0:
                    self.prune(now)
                    last_prune = now
        except KeyboardInterrupt:
            pass
        finally:
            self.sock.close()


def main() -> int:
    parser = argparse.ArgumentParser(description="Standalone SU v1 UDP relay server for TomodachiLife-recomp")
    parser.add_argument("--host", default="0.0.0.0", help="UDP bind host (default: 0.0.0.0)")
    parser.add_argument("--port", type=int, default=39500, help="UDP bind port (default: 39500)")
    parser.add_argument("--verbose", action="store_true", help="Log client join/room/leave events")
    args = parser.parse_args()

    srv = RelayServer(args.host, args.port, verbose=args.verbose)
    signal.signal(signal.SIGTERM, lambda *_: setattr(srv, "running", False))
    srv.serve_forever()
    return 0


if __name__ == "__main__":
    sys.exit(main())
