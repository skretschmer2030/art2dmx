#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Simon Kretschmer
"""
sACN (E1.31) -> Unicast Art-Net v4 Bridge with Tkinter Status GUI
=================================================================

Receives sACN (ANSI E1.31) DMX frames locally from MA dot2 onPC (UDP port 5568,
default sACN Universe 1 -> Art-Net Universe 0), discovers Art-Net nodes on the
LAN/Wi-Fi via ArtPoll (0x2000) / ArtPollReply (0x2100) on UDP port 6454, and
forwards every DMX frame via low-latency Wi-Fi UNICAST ArtDmx (0x5000) to all
subscribed clients.

Features:
- Zero external dependencies (uses only Python standard library + built-in tkinter).
- Multi-homing support on Windows (joins sACN multicast on all local IPv4 adapters,
  including localhost 127.0.0.1, and broadcasts ArtPoll on all subnet broadcast IPs).
- Live GUI dashboard showing:
  * sACN Input status (Online/Offline, Sender Name & IP, Universe, FPS, RX packets,
    live preview of DMX channels 1..16).
  * Discovered Art-Net Unicast Clients table (IP, MAC, Short/Long Name, Subscribed
    Universe, TX packets sent, last seen age).
  * Manual client IP add (optional fallback) & "Send ArtPoll Now" button.
- Headless mode via `--no-gui` if needed.
"""

import argparse
import ipaddress
import select
import socket
import struct
import sys
import threading
import time
from dataclasses import dataclass, field
from typing import Dict, List, Optional, Set, Tuple

# ---------------------------------------------------------------------------
# Protocol Constants
# ---------------------------------------------------------------------------
SACN_UDP_PORT = 5568
SACN_MIN_LEN = 126
SACN_ACN_PID = b"ASC-E1.17\x00\x00\x00"
SACN_VECTOR_ROOT_DATA = 0x00000004
SACN_VECTOR_FRAME_DATA = 0x00000002
SACN_VECTOR_DMP_SET_PROP = 0x02
SACN_DMP_ADDR_DATA_TYPE = 0xA1
SACN_OPT_PREVIEW = 0x80
SACN_OPT_TERMINATED = 0x40

ARTNET_UDP_PORT = 6454
ARTNET_ID = b"Art-Net\x00"
ARTNET_OPCODE_POLL = 0x2000
ARTNET_OPCODE_POLL_REPLY = 0x2100
ARTNET_OPCODE_DMX = 0x5000
ARTNET_PROT_VER = 14

POLL_INTERVAL_S = 5.0
BCAST_POLL_INTERVAL_S = 15.0
CLIENT_TIMEOUT_S = 20.0
SACN_TIMEOUT_S = 3.0
KEEPALIVE_IDLE_THRESHOLD_S = 0.25
KEEPALIVE_INTERVAL_S = 0.5


@dataclass
class ArtNetClient:
    ip: str
    port: int = ARTNET_UDP_PORT
    short_name: str = "Art-Net Node"
    long_name: str = ""
    mac: str = "-"
    universe: int = 0
    last_seen: float = field(default_factory=time.monotonic)
    tx_packets: int = 0
    manual: bool = False


@dataclass
class SacnUniverseState:
    sacn_universe: int
    artnet_universe: int
    source_ip: str = "-"
    source_name: str = "-"
    last_rx: float = 0.0
    rx_packets: int = 0
    fps: int = 0
    _fps_count: int = 0
    sequence: int = 0
    dmx_preview: bytes = b"\x00" * 16


class SacnToArtNetBridge:
    def __init__(
        self,
        sacn_universe: int = 1,
        artnet_universe: int = 0,
        bind_ip: str = "0.0.0.0",
        manual_clients: Optional[List[str]] = None,
    ):
        self.sacn_universe = sacn_universe
        self.artnet_universe = artnet_universe
        self.bind_ip = bind_ip

        self.lock = threading.Lock()
        self.running = False

        self.clients: Dict[str, ArtNetClient] = {}
        if manual_clients:
            for cip in manual_clients:
                cip = cip.strip()
                if cip:
                    self.clients[cip] = ArtNetClient(
                        ip=cip,
                        short_name="Manual Client",
                        long_name="Static Unicast Target",
                        universe=artnet_universe,
                        manual=True,
                    )

        self.sacn_state = SacnUniverseState(
            sacn_universe=sacn_universe,
            artnet_universe=artnet_universe,
        )
        self.total_sacn_rx = 0
        self.total_artnet_tx = 0
        self.total_polls_sent = 0
        self.local_ips: Set[str] = set()
        self.status_log: List[str] = []

        self._sacn_socks: List[socket.socket] = []
        self._artnet_sock: Optional[socket.socket] = None
        self._art_seq: int = 1

    def log(self, msg: str) -> None:
        ts = time.strftime("%H:%M:%S")
        line = f"[{ts}] {msg}"
        print(line, flush=True)
        with self.lock:
            self.status_log.append(line)
            if len(self.status_log) > 100:
                self.status_log = self.status_log[-100:]

    # -----------------------------------------------------------------------
    # Network Interface Discovery (Windows / Linux multi-NIC safe)
    # -----------------------------------------------------------------------
    def _discover_local_ipv4s(self) -> List[str]:
        ips: Set[str] = {"127.0.0.1"}
        try:
            hostname = socket.gethostname()
            for info in socket.getaddrinfo(hostname, None, socket.AF_INET):
                ip = info[4][0]
                if ip:
                    ips.add(ip)
        except Exception:
            pass

        # Also probe default outbound interface IP (including 192.168.178.x Fritz!Box LAN)
        for probe_target in ("192.168.178.1", "192.168.1.1", "192.168.0.1", "10.255.255.255", "8.8.8.8"):
            try:
                s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                s.connect((probe_target, 80))
                ip = s.getsockname()[0]
                s.close()
                if ip:
                    ips.add(ip)
            except Exception:
                pass

        # On Windows, ipconfig / socket.gethostbyname_ex lists all adapter IPv4s
        try:
            _, _, host_ips = socket.gethostbyname_ex(socket.gethostname())
            for ip in host_ips:
                if ip:
                    ips.add(ip)
        except Exception:
            pass

        with self.lock:
            self.local_ips = set(ips)
        return sorted(ips)

    def _get_broadcast_targets(self) -> List[str]:
        subnet_bcasts: Set[str] = set()
        for ip in self._discover_local_ipv4s():
            if ip.startswith("127.") or ip.startswith("172."):
                continue
            try:
                net = ipaddress.IPv4Network(f"{ip}/24", strict=False)
                subnet_bcasts.add(str(net.broadcast_address))
            except Exception:
                pass
        # Prefer single subnet broadcast (e.g. 192.168.178.255) to avoid sending duplicate Wi-Fi broadcasts
        if subnet_bcasts:
            return sorted(subnet_bcasts)
        return ["255.255.255.255"]

    # -----------------------------------------------------------------------
    # Socket Setup
    # -----------------------------------------------------------------------
    @staticmethod
    def _sacn_multicast_group(universe: int) -> str:
        hi = (universe >> 8) & 0xFF
        lo = universe & 0xFF
        return f"239.255.{hi}.{lo}"

    def _create_single_sacn_sock(self, bind_addr: str, mcast_addr: str, iface_ips: List[str]) -> Optional[socket.socket]:
        try:
            sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            try:
                sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 262144)
            except Exception:
                pass
            try:
                sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)
            except Exception:
                pass

            sock.bind((bind_addr, SACN_UDP_PORT))
            sock.setblocking(False)

            for iface_ip in iface_ips:
                try:
                    mreq = socket.inet_aton(mcast_addr) + socket.inet_aton(iface_ip)
                    sock.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, mreq)
                except OSError:
                    pass
            return sock
        except OSError as e:
            self.log(f"Could not bind sACN on {bind_addr}:{SACN_UDP_PORT}: {e}")
            return None

    def _open_sacn_sockets(self) -> List[socket.socket]:
        mcast_addr = self._sacn_multicast_group(self.sacn_universe)
        local_ips = self._discover_local_ipv4s()
        socks: List[socket.socket] = []
        bound_addrs: List[str] = []

        # On Windows, when dot2 binds to a specific adapter IP (e.g. 192.168.178.183:5568),
        # a wildcard socket on 0.0.0.0:5568 will NOT receive packets intercepted by the
        # specific bind unless we ALSO bind a socket with SO_REUSEADDR to that specific IP!
        if self.bind_ip != "0.0.0.0":
            s = self._create_single_sacn_sock(self.bind_ip, mcast_addr, [self.bind_ip, "0.0.0.0"])
            if s:
                socks.append(s)
                bound_addrs.append(self.bind_ip)
        else:
            # 1. Bind wildcard 0.0.0.0:5568
            s_any = self._create_single_sacn_sock("0.0.0.0", mcast_addr, ["0.0.0.0"] + local_ips)
            if s_any:
                socks.append(s_any)
                bound_addrs.append("0.0.0.0")

            # 2. Also bind explicitly to each local IPv4 (e.g. 192.168.178.183, 127.0.0.1)
            for ip in local_ips:
                s_ip = self._create_single_sacn_sock(ip, mcast_addr, [ip])
                if s_ip:
                    socks.append(s_ip)
                    bound_addrs.append(ip)

        self.log(
            f"sACN listening on UDP {SACN_UDP_PORT} (Uni {self.sacn_universe}, "
            f"Mcast {mcast_addr}, bound={','.join(bound_addrs)})"
        )
        return socks

    def _open_artnet_socket(self) -> socket.socket:
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        try:
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 262144)
        except Exception:
            pass
        try:
            # DSCP EF (0xB8) / Low-Delay TOS so Wi-Fi WMM prioritizes Unicast ArtDmx frames
            sock.setsockopt(socket.IPPROTO_IP, socket.IP_TOS, 0xB8)
        except Exception:
            pass

        try:
            sock.bind((self.bind_ip, ARTNET_UDP_PORT))
            bound_port = ARTNET_UDP_PORT
        except OSError as e:
            # Fallback to ephemeral port if another Art-Net app owns 6454 on the PC.
            # (Our ESP32 sends ArtPollReply to both the source port and 6454!)
            sock.bind((self.bind_ip, 0))
            bound_port = sock.getsockname()[1]
            self.log(
                f"Note: UDP 6454 in use ({e}); bound Art-Net socket to port {bound_port}"
            )

        sock.settimeout(0.2)
        self.log(
            f"Art-Net ready on UDP port {bound_port} (Target Art-Net Universe {self.artnet_universe})"
        )
        return sock

    # -----------------------------------------------------------------------
    # Art-Net Packet Builders & Parsers
    # -----------------------------------------------------------------------
    @staticmethod
    def _build_art_poll() -> bytes:
        # ArtPoll (14 bytes): ID(8) + OpCode(2 LE = 0x2000) + ProtVer(2 BE = 14) + Flags(1) + Priority(1)
        return struct.pack("<8sH", ARTNET_ID, ARTNET_OPCODE_POLL) + struct.pack(
            ">HBB", ARTNET_PROT_VER, 0x00, 0x00
        )

    def _build_art_dmx(self, dmx_payload: bytes, artnet_universe: int) -> bytes:
        # Ensure even length (2..512) per Art-Net spec
        dmx_len = min(len(dmx_payload), 512)
        if dmx_len < 2:
            dmx_payload = dmx_payload.ljust(2, b"\x00")
            dmx_len = 2
        elif dmx_len % 2 == 1:
            dmx_payload = dmx_payload[:dmx_len] + b"\x00"
            dmx_len += 1
        else:
            dmx_payload = dmx_payload[:dmx_len]

        seq = self._art_seq
        self._art_seq = 1 if seq >= 255 else (seq + 1)

        sub_uni = artnet_universe & 0xFF
        net = (artnet_universe >> 8) & 0x7F

        header = (
            struct.pack("<8sH", ARTNET_ID, ARTNET_OPCODE_DMX)
            + struct.pack(">HBBBBH", ARTNET_PROT_VER, seq, 0, sub_uni, net, dmx_len)
        )
        return header + dmx_payload

    def send_art_poll(self, force_broadcast: bool = True) -> None:
        sock = self._artnet_sock
        if not sock:
            return
        pkt = self._build_art_poll()

        with self.lock:
            known_ips = [c.ip for c in self.clients.values() if not c.manual]

        if force_broadcast or not known_ips:
            for bcast_ip in self._get_broadcast_targets():
                try:
                    sock.sendto(pkt, (bcast_ip, ARTNET_UDP_PORT))
                except OSError:
                    pass
        else:
            # Poll known clients via Unicast so we don't stall Wi-Fi with 1 Mbps broadcasts!
            for cip in known_ips:
                try:
                    sock.sendto(pkt, (cip, ARTNET_UDP_PORT))
                except OSError:
                    pass

        with self.lock:
            self.total_polls_sent += 1

    def add_manual_client(self, ip: str, universe: Optional[int] = None) -> None:
        ip = ip.strip()
        if not ip:
            return
        uni = self.artnet_universe if universe is None else universe
        with self.lock:
            self.clients[ip] = ArtNetClient(
                ip=ip,
                short_name="Manual Client",
                long_name="Added manually in GUI",
                universe=uni,
                last_seen=time.monotonic(),
                manual=True,
            )
        self.log(f"Added manual Unicast client {ip} (Universe {uni})")

    def remove_client(self, ip: str) -> None:
        with self.lock:
            if ip in self.clients:
                del self.clients[ip]
        self.log(f"Removed client {ip}")

    def _handle_artnet_rx(self, data: bytes, addr: Tuple[str, int]) -> None:
        src_ip, src_port = addr
        if len(data) < 10 or data[:8] != ARTNET_ID:
            return

        opcode = struct.unpack_from("<H", data, 8)[0]

        # If dot2 on the local PC is sending ArtDmx (0x5000) directly, forward it via Unicast too!
        if opcode == ARTNET_OPCODE_DMX and len(data) >= 18:
            with self.lock:
                is_local_sender = (src_ip in self.local_ips) or src_ip.startswith("127.")
            if is_local_sender:
                prot_ver = struct.unpack_from(">H", data, 10)[0]
                seq = data[12]
                sub_uni = data[14]
                net = data[15] & 0x7F
                uni = (net << 8) | sub_uni
                dmx_len = min(struct.unpack_from(">H", data, 16)[0], 512)
                if prot_ver >= ARTNET_PROT_VER and uni == self.artnet_universe and len(data) >= 18 + dmx_len:
                    dmx_bytes = data[18 : 18 + dmx_len]
                    now = time.monotonic()
                    with self.lock:
                        self.total_sacn_rx += 1
                        st = self.sacn_state
                        st.source_ip = src_ip
                        st.source_name = "Local Art-Net (dot2)"
                        st.last_rx = now
                        st.rx_packets += 1
                        st._fps_count += 1
                        st.sequence = seq
                        st.dmx_preview = dmx_bytes[:16].ljust(16, b"\x00")
                    self._forward_to_unicast_clients(dmx_bytes)
            return

        if opcode != ARTNET_OPCODE_POLL_REPLY or len(data) < 207:
            return

        # Ignore our own packets if any
        with self.lock:
            if src_ip in self.local_ips and src_ip != "127.0.0.1":
                return

        net_sw = data[18] & 0x7F
        sub_sw = data[19] & 0x0F
        sw_out0 = data[190] & 0x0F
        port_universe = (net_sw << 8) | (sub_sw << 4) | sw_out0

        short_name = data[26:44].split(b"\x00", 1)[0].decode("utf-8", errors="replace").strip()
        long_name = data[44:108].split(b"\x00", 1)[0].decode("utf-8", errors="replace").strip()
        mac_bytes = data[201:207]
        mac_str = ":".join(f"{b:02X}" for b in mac_bytes) if any(mac_bytes) else "-"

        now = time.monotonic()
        is_new = False
        with self.lock:
            client = self.clients.get(src_ip)
            if client is None:
                is_new = True
                client = ArtNetClient(ip=src_ip)
                self.clients[src_ip] = client

            client.short_name = short_name or "Art-Net Node"
            client.long_name = long_name
            client.mac = mac_str
            client.universe = port_universe
            client.last_seen = now

        if is_new:
            # Also ensure sACN multicast is joined on the local interface facing this client
            try:
                probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                probe.connect((src_ip, ARTNET_UDP_PORT))
                local_iface = probe.getsockname()[0]
                probe.close()
                if local_iface and local_iface not in self.local_ips:
                    with self.lock:
                        self.local_ips.add(local_iface)
                    mcast_addr = self._sacn_multicast_group(self.sacn_universe)
                    for s in list(self._sacn_socks):
                        try:
                            mreq = socket.inet_aton(mcast_addr) + socket.inet_aton(local_iface)
                            s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, mreq)
                        except Exception:
                            pass
                    s_new = self._create_single_sacn_sock(local_iface, mcast_addr, [local_iface])
                    if s_new:
                        self._sacn_socks.append(s_new)
                    self.log(f"Bound & joined sACN {mcast_addr} on LAN interface {local_iface}")
            except Exception:
                pass

            self.log(
                f"Discovered Art-Net client: {src_ip} '{short_name}' "
                f"(MAC {mac_str}, Subscribed Uni {port_universe})"
            )

    # -----------------------------------------------------------------------
    # sACN Receiver & Unicast Forwarder
    # -----------------------------------------------------------------------
    def _parse_sacn_dmx(self, data: bytes) -> Optional[Tuple[int, int, str, bytes]]:
        """
        Validate an E1.31 sACN data packet.
        Returns (universe, sequence, source_name, dmx_bytes) or None.
        """
        if len(data) < SACN_MIN_LEN:
            return None
        preamble, postamble = struct.unpack_from(">HH", data, 0)
        if preamble != 0x0010 or postamble != 0x0000:
            return None
        if data[4:16] != SACN_ACN_PID:
            return None

        root_vec = struct.unpack_from(">I", data, 18)[0]
        if root_vec != SACN_VECTOR_ROOT_DATA:
            return None

        frame_vec = struct.unpack_from(">I", data, 40)[0]
        if frame_vec != SACN_VECTOR_FRAME_DATA:
            return None

        seq = data[111]
        options = data[112]
        universe = struct.unpack_from(">H", data, 113)[0]

        if (options & SACN_OPT_PREVIEW) or (options & SACN_OPT_TERMINATED):
            return None

        dmp_vec = data[117]
        addr_type = data[118]
        prop_count = struct.unpack_from(">H", data, 123)[0]
        start_code = data[125]

        if (
            dmp_vec != SACN_VECTOR_DMP_SET_PROP
            or addr_type != SACN_DMP_ADDR_DATA_TYPE
            or start_code != 0x00
            or prop_count < 1
        ):
            return None

        dmx_len = min(prop_count - 1, 512)
        if len(data) < 126 + dmx_len:
            return None

        source_name = (
            data[44:108].split(b"\x00", 1)[0].decode("utf-8", errors="replace").strip()
        )
        dmx_payload = data[126 : 126 + dmx_len]
        return universe, seq, source_name, dmx_payload

    def _forward_to_unicast_clients(self, dmx_payload: bytes) -> None:
        sock = self._artnet_sock
        if not sock:
            return

        now = time.monotonic()
        with self.lock:
            # Prune expired dynamic clients
            expired = [
                ip
                for ip, c in self.clients.items()
                if not c.manual and (now - c.last_seen) > CLIENT_TIMEOUT_S
            ]
            for ip in expired:
                del self.clients[ip]
            target_clients = list(self.clients.values())

        for ip in expired:
            self.log(f"Client timed out: {ip}")

        if not target_clients:
            return

        pkt = self._build_art_dmx(dmx_payload, self.artnet_universe)
        sent_count = 0
        for client in target_clients:
            # Send to all clients subscribed to our target Art-Net universe
            if client.universe == self.artnet_universe:
                try:
                    sock.sendto(pkt, (client.ip, client.port))
                    sent_count += 1
                    with self.lock:
                        client.tx_packets += 1
                except OSError:
                    pass

        if sent_count > 0:
            with self.lock:
                self.total_artnet_tx += sent_count

    # -----------------------------------------------------------------------
    # Worker Threads
    # -----------------------------------------------------------------------
    def _sacn_loop(self) -> None:
        fps_timer = time.monotonic()
        last_seen_seq: Optional[int] = None
        last_seen_time: float = 0.0
        last_forward_time: float = 0.0
        latest_dmx_bytes: Optional[bytes] = None

        while self.running:
            socks = list(self._sacn_socks)
            if not socks:
                time.sleep(0.2)
                continue

            try:
                readable, _, _ = select.select(socks, [], [], 0.1)
            except Exception:
                time.sleep(0.05)
                continue

            now = time.monotonic()
            for sock in readable:
                while True:
                    try:
                        data, addr = sock.recvfrom(1024)
                    except (BlockingIOError, socket.timeout, OSError):
                        break

                    if not data:
                        break

                    parsed = self._parse_sacn_dmx(data)
                    if parsed is not None:
                        uni, seq, src_name, dmx_bytes = parsed
                        if uni == self.sacn_universe:
                            # Deduplicate if multiple local sockets received the exact same multicast frame
                            if seq == last_seen_seq and (now - last_seen_time) < 0.005:
                                continue
                            last_seen_seq = seq
                            last_seen_time = now
                            latest_dmx_bytes = dmx_bytes
                            last_forward_time = now

                            with self.lock:
                                self.total_sacn_rx += 1
                                st = self.sacn_state
                                st.source_ip = addr[0]
                                st.source_name = src_name or "sACN Source"
                                st.last_rx = now
                                st.rx_packets += 1
                                st._fps_count += 1
                                st.sequence = seq
                                st.dmx_preview = dmx_bytes[:16].ljust(16, b"\x00")

                            self._forward_to_unicast_clients(dmx_bytes)

            # While dot2 sACN is online, only send a keep-alive if dot2 has been silent
            # for >= 250 ms (static scene), never during an active 30 FPS stream!
            with self.lock:
                last_rx = self.sacn_state.last_rx
                sacn_online = (last_rx > 0) and ((now - last_rx) <= SACN_TIMEOUT_S)
            if (
                sacn_online
                and latest_dmx_bytes is not None
                and (now - last_rx) >= KEEPALIVE_IDLE_THRESHOLD_S
                and (now - last_forward_time) >= KEEPALIVE_INTERVAL_S
            ):
                last_forward_time = now
                self._forward_to_unicast_clients(latest_dmx_bytes)

            # 1-second FPS counter update
            elapsed = now - fps_timer
            if elapsed >= 1.0:
                with self.lock:
                    st = self.sacn_state
                    if (now - st.last_rx) <= SACN_TIMEOUT_S:
                        st.fps = int(round(st._fps_count / elapsed))
                    else:
                        st.fps = 0
                    st._fps_count = 0
                fps_timer = now

    def _artnet_loop(self) -> None:
        last_poll = 0.0
        last_bcast_poll = 0.0
        while self.running:
            sock = self._artnet_sock
            if not sock:
                time.sleep(0.2)
                continue

            now = time.monotonic()
            if (now - last_poll) >= POLL_INTERVAL_S:
                do_bcast = (now - last_bcast_poll) >= BCAST_POLL_INTERVAL_S
                self.send_art_poll(force_broadcast=do_bcast)
                last_poll = now
                if do_bcast:
                    last_bcast_poll = now

            try:
                data, addr = sock.recvfrom(1024)
                if data:
                    self._handle_artnet_rx(data, addr)
            except socket.timeout:
                pass
            except OSError:
                break

    def start(self) -> None:
        if self.running:
            return
        # On Windows, request 1 ms kernel timer resolution (instead of default 15.625 ms)
        # so both dot2 and Python wake with 1 ms precision.
        if sys.platform == "win32":
            try:
                import ctypes
                ctypes.windll.winmm.timeBeginPeriod(1)
                self.log("Windows 1 ms high-precision timer enabled (timeBeginPeriod(1))")
            except Exception:
                pass
        self._sacn_socks = self._open_sacn_sockets()
        self._artnet_sock = self._open_artnet_socket()
        self.running = True

        threading.Thread(target=self._sacn_loop, name="SacnRxThread", daemon=True).start()
        threading.Thread(target=self._artnet_loop, name="ArtNetPollThread", daemon=True).start()

    def stop(self) -> None:
        self.running = False
        for s in list(self._sacn_socks) + ([self._artnet_sock] if self._artnet_sock else []):
            if s:
                try:
                    s.close()
                except Exception:
                    pass
        self._sacn_socks = []
        self._artnet_sock = None


# ---------------------------------------------------------------------------
# Tkinter GUI Dashboard
# ---------------------------------------------------------------------------
def run_gui(bridge: SacnToArtNetBridge) -> None:
    import tkinter as tk
    from tkinter import ttk

    root = tk.Tk()
    root.title("art2dmx — sACN to Unicast Art-Net Bridge")
    root.geometry("820x600")
    root.minsize(720, 520)
    root.configure(bg="#1e2030")

    style = ttk.Style(root)
    try:
        style.theme_use("clam")
    except Exception:
        pass

    bg_dark = "#1e2030"
    bg_card = "#282a3d"
    fg_text = "#f8f8f2"
    fg_muted = "#a6adc8"
    accent_purple = "#8b63da"
    accent_green = "#10b981"
    accent_red = "#f43f5e"

    style.configure("TFrame", background=bg_dark)
    style.configure("Card.TFrame", background=bg_card)
    style.configure("TLabel", background=bg_card, foreground=fg_text, font=("Segoe UI", 10))
    style.configure("Header.TLabel", background=bg_dark, foreground=fg_text, font=("Segoe UI", 13, "bold"))
    style.configure("Section.TLabel", background=bg_card, foreground="#cba6f7", font=("Segoe UI", 11, "bold"))
    style.configure("Muted.TLabel", background=bg_card, foreground=fg_muted, font=("Segoe UI", 9))
    style.configure("Mono.TLabel", background=bg_card, foreground="#89dceb", font=("Consolas", 10))
    style.configure(
        "Treeview",
        background="#181926",
        foreground=fg_text,
        fieldbackground="#181926",
        rowheight=26,
        font=("Segoe UI", 10),
    )
    style.configure(
        "Treeview.Heading",
        background="#313244",
        foreground=fg_text,
        font=("Segoe UI", 10, "bold"),
    )
    style.map("Treeview", background=[("selected", accent_purple)])

    main = ttk.Frame(root, padding=12)
    main.pack(fill=tk.BOTH, expand=True)

    # Top Title Bar
    top_bar = ttk.Frame(main)
    top_bar.pack(fill=tk.X, pady=(0, 8))
    ttk.Label(
        top_bar,
        text="art2dmx — sACN (E1.31) ➔ Unicast Art-Net Bridge",
        style="Header.TLabel",
    ).pack(side=tk.LEFT)

    poll_btn = tk.Button(
        top_bar,
        text="Send ArtPoll Now",
        bg=accent_purple,
        fg="#ffffff",
        activebackground="#ec4887",
        activeforeground="#ffffff",
        relief=tk.FLAT,
        padx=12,
        pady=4,
        command=bridge.send_art_poll,
    )
    poll_btn.pack(side=tk.RIGHT)

    # 1. sACN Input Status Card
    sacn_card = ttk.Frame(main, style="Card.TFrame", padding=12)
    sacn_card.pack(fill=tk.X, pady=(0, 10))

    sacn_top = ttk.Frame(sacn_card, style="Card.TFrame")
    sacn_top.pack(fill=tk.X)
    ttk.Label(
        sacn_top,
        text=f"1. sACN Input (UDP {SACN_UDP_PORT}) ➔ Art-Net Universe {bridge.artnet_universe}",
        style="Section.TLabel",
    ).pack(side=tk.LEFT)

    sacn_badge = tk.Label(
        sacn_top,
        text="WAITING FOR sACN",
        bg=accent_red,
        fg="#ffffff",
        font=("Segoe UI", 9, "bold"),
        padx=8,
        pady=2,
    )
    sacn_badge.pack(side=tk.RIGHT)

    info_grid = ttk.Frame(sacn_card, style="Card.TFrame")
    info_grid.pack(fill=tk.X, pady=(8, 4))

    lbl_source = ttk.Label(info_grid, text="Source: -")
    lbl_source.grid(row=0, column=0, sticky=tk.W, padx=(0, 24))

    lbl_uni = ttk.Label(
        info_grid,
        text=f"sACN Uni: {bridge.sacn_universe} ➔ Art-Net Uni: {bridge.artnet_universe}",
    )
    lbl_uni.grid(row=0, column=1, sticky=tk.W, padx=(0, 24))

    lbl_fps = ttk.Label(info_grid, text="FPS: 0")
    lbl_fps.grid(row=0, column=2, sticky=tk.W, padx=(0, 24))

    lbl_counters = ttk.Label(info_grid, text="sACN RX: 0  |  Art-Net Unicast TX: 0  |  ArtPolls: 0")
    lbl_counters.grid(row=0, column=3, sticky=tk.W)

    lbl_dmx = ttk.Label(sacn_card, text="Ch 1..16: -", style="Mono.TLabel")
    lbl_dmx.pack(anchor=tk.W, pady=(4, 0))

    # 2. Connected Art-Net Unicast Clients Card
    clients_card = ttk.Frame(main, style="Card.TFrame", padding=12)
    clients_card.pack(fill=tk.BOTH, expand=True, pady=(0, 10))

    clients_header = ttk.Frame(clients_card, style="Card.TFrame")
    clients_header.pack(fill=tk.X, pady=(0, 6))
    lbl_clients_title = ttk.Label(
        clients_header,
        text="2. Connected Art-Net Unicast Clients (Discovered via ArtPollReply)",
        style="Section.TLabel",
    )
    lbl_clients_title.pack(side=tk.LEFT)

    # Manual IP add bar
    manual_frame = ttk.Frame(clients_header, style="Card.TFrame")
    manual_frame.pack(side=tk.RIGHT)
    ttk.Label(manual_frame, text="Add IP:", style="Muted.TLabel").pack(side=tk.LEFT, padx=(0, 4))
    ip_entry = tk.Entry(
        manual_frame,
        width=15,
        bg="#181926",
        fg=fg_text,
        insertbackground=fg_text,
        relief=tk.FLAT,
    )
    ip_entry.pack(side=tk.LEFT, padx=(0, 4))

    def on_add_ip() -> None:
        ip = ip_entry.get().strip()
        if ip:
            bridge.add_manual_client(ip)
            ip_entry.delete(0, tk.END)

    add_btn = tk.Button(
        manual_frame,
        text="Add",
        bg="#454a66",
        fg="#ffffff",
        relief=tk.FLAT,
        padx=8,
        command=on_add_ip,
    )
    add_btn.pack(side=tk.LEFT)

    columns = ("ip", "name", "mac", "universe", "tx_packets", "last_seen")
    tree = ttk.Treeview(clients_card, columns=columns, show="headings", height=7)
    tree.heading("ip", text="Client IP")
    tree.heading("name", text="Node Name")
    tree.heading("mac", text="MAC Address")
    tree.heading("universe", text="Art-Net Uni")
    tree.heading("tx_packets", text="Unicast Frames Sent")
    tree.heading("last_seen", text="Last Seen")

    tree.column("ip", width=125, anchor=tk.W)
    tree.column("name", width=210, anchor=tk.W)
    tree.column("mac", width=135, anchor=tk.CENTER)
    tree.column("universe", width=90, anchor=tk.CENTER)
    tree.column("tx_packets", width=135, anchor=tk.E)
    tree.column("last_seen", width=95, anchor=tk.CENTER)
    tree.pack(fill=tk.BOTH, expand=True)

    # 3. Event Log Card
    log_card = ttk.Frame(main, style="Card.TFrame", padding=10)
    log_card.pack(fill=tk.X)
    ttk.Label(log_card, text="3. Activity Log", style="Section.TLabel").pack(anchor=tk.W)
    log_text = tk.Text(
        log_card,
        height=5,
        bg="#181926",
        fg="#a6e3a1",
        font=("Consolas", 9),
        relief=tk.FLAT,
        state=tk.DISABLED,
    )
    log_text.pack(fill=tk.X, pady=(4, 0))

    last_log_count = 0

    def refresh_ui() -> None:
        nonlocal last_log_count
        now = time.monotonic()

        with bridge.lock:
            st = bridge.sacn_state
            online = (st.last_rx > 0) and ((now - st.last_rx) <= SACN_TIMEOUT_S)
            src_str = f"{st.source_name} ({st.source_ip})" if online else "-"
            fps_val = st.fps if online else 0
            rx_total = bridge.total_sacn_rx
            tx_total = bridge.total_artnet_tx
            polls_total = bridge.total_polls_sent
            dmx_prev = st.dmx_preview
            clients_snapshot = list(bridge.clients.values())
            logs_snapshot = list(bridge.status_log)

        if online:
            sacn_badge.config(text=f"sACN ONLINE ({fps_val} FPS)", bg=accent_green)
        else:
            sacn_badge.config(text="WAITING FOR sACN", bg=accent_red)

        lbl_source.config(text=f"Source: {src_str}")
        lbl_fps.config(text=f"FPS: {fps_val}")
        lbl_counters.config(
            text=f"sACN RX: {rx_total:,}  |  Art-Net Unicast TX: {tx_total:,}  |  ArtPolls: {polls_total:,}"
        )

        ch_str = " ".join(f"{b:3d}" for b in dmx_prev)
        lbl_dmx.config(text=f"Ch 01..16: [{ch_str}]")

        lbl_clients_title.config(
            text=f"2. Connected Art-Net Unicast Clients ({len(clients_snapshot)})"
        )

        # Update Treeview rows
        existing_ids = set(tree.get_children())
        seen_ids = set()
        for c in clients_snapshot:
            age_s = max(0.0, now - c.last_seen)
            age_str = "manual" if c.manual else f"{age_s:.1f}s ago"
            display_name = f"{c.short_name} — {c.long_name}" if c.long_name else c.short_name
            values = (c.ip, display_name, c.mac, c.universe, f"{c.tx_packets:,}", age_str)
            if c.ip in existing_ids:
                tree.item(c.ip, values=values)
            else:
                tree.insert("", tk.END, iid=c.ip, values=values)
            seen_ids.add(c.ip)

        for old_id in existing_ids - seen_ids:
            tree.delete(old_id)

        if len(logs_snapshot) != last_log_count:
            last_log_count = len(logs_snapshot)
            log_text.config(state=tk.NORMAL)
            log_text.delete("1.0", tk.END)
            log_text.insert(tk.END, "\n".join(logs_snapshot[-30:]))
            log_text.see(tk.END)
            log_text.config(state=tk.DISABLED)

        root.after(200, refresh_ui)

    def on_close() -> None:
        bridge.stop()
        root.destroy()

    root.protocol("WM_DELETE_WINDOW", on_close)
    root.after(200, refresh_ui)
    root.mainloop()


# ---------------------------------------------------------------------------
# Entry Point
# ---------------------------------------------------------------------------
def main() -> None:
    parser = argparse.ArgumentParser(
        description="sACN (E1.31) to Unicast Art-Net v4 Bridge with Status GUI"
    )
    parser.add_argument(
        "--sacn-universe",
        type=int,
        default=1,
        help="Input sACN universe from dot2 (1-based, default: 1)",
    )
    parser.add_argument(
        "--artnet-universe",
        type=int,
        default=0,
        help="Output Art-Net universe (0-based, default: 0)",
    )
    parser.add_argument(
        "--bind-ip",
        type=str,
        default="0.0.0.0",
        help="Local IP to bind sockets to (default: 0.0.0.0)",
    )
    parser.add_argument(
        "--client",
        action="append",
        default=[],
        help="Optional static client IP(s) to always unicast to (can be specified multiple times)",
    )
    parser.add_argument(
        "--no-gui",
        action="store_true",
        help="Run in headless console mode without Tkinter GUI",
    )
    args = parser.parse_args()

    bridge = SacnToArtNetBridge(
        sacn_universe=args.sacn_universe,
        artnet_universe=args.artnet_universe,
        bind_ip=args.bind_ip,
        manual_clients=args.client,
    )
    bridge.start()

    if args.no_gui:
        try:
            while True:
                time.sleep(1.0)
        except KeyboardInterrupt:
            bridge.stop()
    else:
        run_gui(bridge)


if __name__ == "__main__":
    main()
