"""
Local Mock eD2k (eDonkey/eMule) Server + Multi-Peer Swarm E2E Test Harness.

Speaks genuine binary eD2k wire framing (0xE3 + uint32 LE len + opcode + payload):
  - Mock eD2k TCP Server: OP_LOGINREQUEST (0x01) -> OP_IDCHANGE (0x40),
                          OP_GETSOURCES (0x19)   -> OP_FOUNDSOURCES (0x42)
  - Mock eD2k TCP Peers:  OP_HELLO (0x01) -> OP_HELLOANSWER (0x4C),
                          OP_REQUESTFILENAME (0x58) -> OP_REQFILENAMEANSWER (0x59),
                          OP_STARTUPLOADREQ (0x54) -> [optional OP_QUEUERANKING (0x5C)] -> OP_ACCEPTUPLOADREQ (0x55),
                          OP_REQUESTPARTS (0x47) -> OP_SENDINGPART (0x46)

Usage:
    python tests/ed2k_test_server.py --self-test build/test_core.exe
"""
import hashlib
import os
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

ED2K_PROTO = 0xE3
OP_LOGINREQUEST = 0x01
OP_GETSOURCES = 0x19
OP_IDCHANGE = 0x40
OP_FOUNDSOURCES = 0x42

OP_HELLO = 0x01
OP_SENDINGPART = 0x46
OP_REQUESTPARTS = 0x47
OP_HELLOANSWER = 0x4C
OP_SETREQFILEID = 0x4F
OP_FILESTATUS = 0x50
OP_STARTUPLOADREQ = 0x54
OP_ACCEPTUPLOADREQ = 0x55
OP_REQUESTFILENAME = 0x58
OP_REQFILENAMEANSWER = 0x59
OP_QUEUERANKING = 0x5C


def md4_pure(data: bytes) -> bytes:
    """Pure Python RFC 1320 MD4 (OpenSSL 3 disables MD4 by default in hashlib)."""
    def rotl(x, n):
        return ((x << n) | (x >> (32 - n))) & 0xFFFFFFFF

    msg = bytearray(data)
    bit_len = len(msg) * 8
    msg.append(0x80)
    while (len(msg) % 64) != 56:
        msg.append(0)
    msg += struct.pack("<Q", bit_len)

    a, b, c, d = 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476

    for off in range(0, len(msg), 64):
        X = struct.unpack_from("<16I", msg, off)
        aa, bb, cc, dd = a, b, c, d

        for k, s in ((0,3),(1,7),(2,11),(3,19),(4,3),(5,7),(6,11),(7,19),
                     (8,3),(9,7),(10,11),(11,19),(12,3),(13,7),(14,11),(15,19)):
            f = (b & c) | ((~b & 0xFFFFFFFF) & d)
            a = rotl((a + f + X[k]) & 0xFFFFFFFF, s)
            a, b, c, d = d, a, b, c

        for k, s in ((0,3),(4,5),(8,9),(12,13),(1,3),(5,5),(9,9),(13,13),
                     (2,3),(6,5),(10,9),(14,13),(3,3),(7,5),(11,9),(15,13)):
            g = (b & c) | (b & d) | (c & d)
            a = rotl((a + g + X[k] + 0x5A827999) & 0xFFFFFFFF, s)
            a, b, c, d = d, a, b, c

        for k, s in ((0,3),(8,9),(4,11),(12,15),(2,3),(10,9),(6,11),(14,15),
                     (1,3),(9,9),(5,11),(13,15),(3,3),(11,9),(7,11),(15,15)):
            h = b ^ c ^ d
            a = rotl((a + h + X[k] + 0x6ED9EBA1) & 0xFFFFFFFF, s)
            a, b, c, d = d, a, b, c

        a = (a + aa) & 0xFFFFFFFF
        b = (b + bb) & 0xFFFFFFFF
        c = (c + cc) & 0xFFFFFFFF
        d = (d + dd) & 0xFFFFFFFF

    return struct.pack("<4I", a, b, c, d)


def recv_exact(conn: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = conn.recv(n - len(buf))
        if not chunk:
            raise EOFError()
        buf.extend(chunk)
    return bytes(buf)


def recv_packet(conn: socket.socket):
    hdr = recv_exact(conn, 6)
    proto = hdr[0]
    pkt_len = struct.unpack_from("<I", hdr, 1)[0]
    op = hdr[5]
    body = recv_exact(conn, pkt_len - 1) if pkt_len > 1 else b""
    return proto, op, body


def send_packet(conn: socket.socket, op: int, payload: bytes = b""):
    hdr = struct.pack("<BIB", ED2K_PROTO, len(payload) + 1, op)
    conn.sendall(hdr + payload)


class MockEd2kServer:
    def __init__(self, file_hash: bytes, peer_ports):
        self.file_hash = file_hash
        self.peer_ports = list(peer_ports)
        self.stop_evt = threading.Event()
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.bind(("127.0.0.1", 0))
        self.port = self.sock.getsockname()[1]
        self.sock.listen(16)
        self.sock.settimeout(0.2)
        self.thread = threading.Thread(target=self._serve, daemon=True)

    def start(self):
        self.thread.start()

    def stop(self):
        self.stop_evt.set()
        self.sock.close()
        self.thread.join(timeout=2)

    def _serve(self):
        while not self.stop_evt.is_set():
            try:
                conn, _ = self.sock.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=self._handle_client, args=(conn,), daemon=True).start()

    def _handle_client(self, conn: socket.socket):
        conn.settimeout(5.0)
        try:
            while not self.stop_evt.is_set():
                _, op, body = recv_packet(conn)
                if op == OP_LOGINREQUEST:
                    # Send OP_IDCHANGE with a HighID (127.0.0.1 -> 0x0100007F)
                    send_packet(conn, OP_IDCHANGE, struct.pack("<II", 0x0100007F, 0))
                elif op == OP_GETSOURCES and len(body) >= 16:
                    req_hash = body[:16]
                    if req_hash == self.file_hash:
                        payload = bytearray(req_hash)
                        payload.append(len(self.peer_ports))
                        ip_bytes = socket.inet_aton("127.0.0.1")
                        for pp in self.peer_ports:
                            payload += ip_bytes + struct.pack("<H", pp)
                        send_packet(conn, OP_FOUNDSOURCES, bytes(payload))
        except Exception:
            pass
        finally:
            conn.close()


class MockEd2kPeer:
    def __init__(self, file_hash: bytes, payload: bytes, filename: str,
                 simulate_queue=False, slow_delay=0.0, corrupt_byte=False,
                 strict_single_conn=False, forever_queue=False,
                 out_of_order=False, drop_after_bytes=0):
        self.file_hash = file_hash
        self.payload = payload
        self.filename = filename
        self.simulate_queue = simulate_queue
        self.slow_delay = slow_delay
        self.corrupt_byte = corrupt_byte
        self.strict_single_conn = strict_single_conn
        self.forever_queue = forever_queue
        self.out_of_order = out_of_order
        self.drop_after_bytes = drop_after_bytes
        self.lock = threading.Lock()
        self.active_conns = 0
        self.dup_violations = 0
        self.total_accepts = 0
        self.stop_evt = threading.Event()
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.bind(("127.0.0.1", 0))
        self.port = self.sock.getsockname()[1]
        self.sock.listen(32)
        self.sock.settimeout(0.2)
        self.thread = threading.Thread(target=self._serve, daemon=True)

    def start(self):
        self.thread.start()

    def stop(self):
        self.stop_evt.set()
        self.sock.close()
        self.thread.join(timeout=2)

    def _serve(self):
        while not self.stop_evt.is_set():
            try:
                conn, _ = self.sock.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            with self.lock:
                self.total_accepts += 1
            threading.Thread(target=self._handle_peer, args=(conn,), daemon=True).start()

    def _handle_peer(self, conn: socket.socket):
        conn.settimeout(5.0)
        with self.lock:
            self.active_conns += 1
            if self.strict_single_conn and self.active_conns > 1:
                self.dup_violations += 1
                self.active_conns -= 1
                conn.close()
                return
        sent_bytes = 0
        try:
            while not self.stop_evt.is_set():
                _, op, body = recv_packet(conn)
                if op == OP_HELLO:
                    ans = b"\x11" * 16 + struct.pack("<IHI", 0x0100007F, self.port, 0) + struct.pack("<IH", 0, 0)
                    send_packet(conn, OP_HELLOANSWER, ans)
                elif op == OP_REQUESTFILENAME and len(body) >= 16:
                    fn_b = self.filename.encode("utf-8")
                    send_packet(conn, OP_REQFILENAMEANSWER, body[:16] + struct.pack("<H", len(fn_b)) + fn_b)
                elif op == OP_SETREQFILEID and len(body) >= 16:
                    send_packet(conn, OP_FILESTATUS, body[:16] + struct.pack("<H", 0))
                elif op == OP_STARTUPLOADREQ:
                    if self.forever_queue:
                        # Simulate real eMule busy peer keeping client queued indefinitely
                        qr = 120
                        while not self.stop_evt.is_set():
                            send_packet(conn, OP_QUEUERANKING, struct.pack("<H", qr) + b"\x00" * 10)
                            time.sleep(0.5)
                        break
                    if self.simulate_queue:
                        send_packet(conn, OP_QUEUERANKING, struct.pack("<H", 3) + b"\x00" * 10)
                        time.sleep(0.05)
                    send_packet(conn, OP_ACCEPTUPLOADREQ, b"")
                elif op == OP_REQUESTPARTS and len(body) >= 40:
                    req_hash = body[:16]
                    if req_hash != self.file_hash:
                        break
                    s0, s1, s2, e0, e1, e2 = struct.unpack_from("<6I", body, 16)
                    frames = []
                    for st, en in ((s0, e0), (s1, e1), (s2, e2)):
                        if en > st and st < len(self.payload):
                            en = min(en, len(self.payload))
                            chunk = bytearray(self.payload[st:en])
                            if self.corrupt_byte and st == 0 and len(chunk) > 0:
                                chunk[0] ^= 0xFF
                            pos = 0
                            while pos < len(chunk):
                                slice_end = min(pos + 10240, len(chunk))
                                frames.append((st + pos, st + slice_end, bytes(chunk[pos:slice_end])))
                                pos = slice_end
                    if self.out_of_order:
                        frames.reverse()
                    for fs, fe, sub in frames:
                        send_packet(conn, OP_SENDINGPART, self.file_hash + struct.pack("<II", fs, fe) + sub)
                        sent_bytes += len(sub)
                        if self.drop_after_bytes > 0 and sent_bytes >= self.drop_after_bytes:
                            return
                        if self.slow_delay > 0:
                            time.sleep(self.slow_delay)
        except Exception:
            pass
        finally:
            with self.lock:
                self.active_conns = max(0, self.active_conns - 1)
            conn.close()


def run_self_test(exe_path: str):
    # Deterministic ~2.11 MiB payload (< 9.28 MiB so eD2k root hash == MD4(payload))
    size = 2 * 1024 * 1024 + 111111
    payload = bytes((i * 131 + 17) & 0xFF for i in range(size))
    file_hash = md4_pure(payload)
    hash_hex = file_hash.hex().upper()
    expected_sha256 = hashlib.sha256(payload).hexdigest()
    print(f"[eD2k E2E] payload={size} bytes, MD4={hash_hex}, SHA256={expected_sha256[:16]}...")

    peer1 = MockEd2kPeer(file_hash, payload, "ed2k_sample.bin", simulate_queue=False, slow_delay=0.002)
    peer2 = MockEd2kPeer(file_hash, payload, "ed2k_sample.bin", simulate_queue=True, slow_delay=0.004)
    bad_peer = MockEd2kPeer(file_hash, payload, "corrupt.bin", corrupt_byte=True)
    peer1.start()
    peer2.start()
    bad_peer.start()

    srv = MockEd2kServer(file_hash, [peer1.port, peer2.port])
    srv.start()

    try:
        with tempfile.TemporaryDirectory(prefix="antget_ed2k_e2e_") as tmpdir:
            # Test 1: Direct embedded multi-peer sources (4 concurrent workers)
            link1 = (f"ed2k://|file|ed2k_direct.bin|{size}|{hash_hex}|/"
                     f"|sources,127.0.0.1:{peer1.port},127.0.0.1:{peer2.port}|/")
            r1 = subprocess.run([exe_path, "--download", link1, tmpdir, "4"], capture_output=True, text=True)
            print("[eD2k Test 1 - Direct Multi-Peer]", r1.stdout.strip())
            assert r1.returncode == 0, f"Test 1 failed: {r1.stdout} {r1.stderr}"
            out1 = os.path.join(tmpdir, "ed2k_direct.bin")
            assert hashlib.sha256(open(out1, "rb").read()).hexdigest() == expected_sha256
            print("[PASS] eD2k Test 1 Direct Multi-Peer MD4 & SHA-256 verified!")

            # Test 2: eD2k Server source discovery + Queue Ranking + Pause/Cold Resume
            link2 = (f"ed2k://|file|ed2k_server_resume.bin|{size}|{hash_hex}|/"
                     f"|server,127.0.0.1:{srv.port}|/")
            r2 = subprocess.run([exe_path, "--download", link2, tmpdir, "4", "--pause-resume"],
                                capture_output=True, text=True)
            print("[eD2k Test 2 - Server Discovery + Pause/Resume]", r2.stdout.strip())
            assert r2.returncode == 0, f"Test 2 failed: {r2.stdout} {r2.stderr}"
            out2 = os.path.join(tmpdir, "ed2k_server_resume.bin")
            assert hashlib.sha256(open(out2, "rb").read()).hexdigest() == expected_sha256
            print("[PASS] eD2k Test 2 Server Discovery + Cold Resume MD4 & SHA-256 verified!")

            # Test 3: Tampered peer data must be rejected by MD4 verification
            link3 = (f"ed2k://|file|ed2k_corrupt.bin|{size}|{hash_hex}|/"
                     f"|sources,127.0.0.1:{bad_peer.port}|/")
            r3 = subprocess.run([exe_path, "--download", link3, tmpdir, "2"], capture_output=True, text=True)
            print("[eD2k Test 3 - Corrupted Data Rejection]", r3.stdout.strip())
            assert r3.returncode != 0, "Test 3 should have failed MD4 check!"
            assert not os.path.exists(os.path.join(tmpdir, "ed2k_corrupt.bin")), "Corrupted file must not finalize!"
            print("[PASS] eD2k Test 3 Tampered Data cleanly rejected by MD4 verification!")

            # Test 4: Real-world 8-thread stress regression:
            #   - strict_single_conn (kicks duplicate IP connections like real eMule)
            #   - out_of_order 10KB frames across 3 pipelined blocks
            #   - flaky peer drops mid-segment (must rescue cleanly, zero red SEG_ERROR)
            #   - forever-queued peer (must NOT hang at 100% once all segments finish!)
            strict_fast1 = MockEd2kPeer(file_hash, payload, "stress.bin",
                                        strict_single_conn=True, out_of_order=True)
            strict_fast2 = MockEd2kPeer(file_hash, payload, "stress.bin",
                                        strict_single_conn=True, out_of_order=True)
            flaky_drop = MockEd2kPeer(file_hash, payload, "stress.bin",
                                      strict_single_conn=True, drop_after_bytes=120000)
            forever_q = MockEd2kPeer(file_hash, payload, "stress.bin",
                                     strict_single_conn=True, forever_queue=True)
            for p in (strict_fast1, strict_fast2, flaky_drop, forever_q):
                p.start()
            try:
                t_start = time.time()
                link4 = (f"ed2k://|file|ed2k_stress8.bin|{size}|{hash_hex}|/"
                         f"|sources,127.0.0.1:{strict_fast1.port},127.0.0.1:{strict_fast2.port},"
                         f"127.0.0.1:{flaky_drop.port},127.0.0.1:{forever_q.port}|/")
                r4 = subprocess.run([exe_path, "--download", link4, tmpdir, "8"], capture_output=True, text=True)
                elapsed = time.time() - t_start
                print(f"[eD2k Test 4 - 8-Thread Strict/OOO/Drop/Queue ({elapsed:.2f}s)]", r4.stdout.strip())
                assert r4.returncode == 0, f"Test 4 failed: {r4.stdout} {r4.stderr}"
                assert elapsed < 15.0, f"Test 4 hung too long on forever_queue peer ({elapsed:.2f}s)!"
                for name, p in (("fast1", strict_fast1), ("fast2", strict_fast2),
                                ("flaky", flaky_drop), ("queue", forever_q)):
                    assert p.dup_violations == 0, f"Duplicate IP violation on {name}: {p.dup_violations}"
                # Verify healthy peers reused connections instead of reconnecting per segment
                assert strict_fast1.total_accepts <= 2 and strict_fast2.total_accepts <= 2, (
                    f"Expected connection reuse, got accepts=({strict_fast1.total_accepts}, {strict_fast2.total_accepts})"
                )
                out4 = os.path.join(tmpdir, "ed2k_stress8.bin")
                assert hashlib.sha256(open(out4, "rb").read()).hexdigest() == expected_sha256
                print("[PASS] eD2k Test 4 8-Thread Stress (Zero Dup-IP, Reused Conns, OOO Hole-Free, No 100% Hang) verified!")
            finally:
                for p in (strict_fast1, strict_fast2, flaky_drop, forever_q):
                    p.stop()
    finally:
        srv.stop()
        peer1.stop()
        peer2.stop()
        bad_peer.stop()


if __name__ == "__main__":
    if len(sys.argv) >= 3 and sys.argv[1] == "--self-test":
        run_self_test(sys.argv[2])
    else:
        print("Usage: python tests/ed2k_test_server.py --self-test build/test_core.exe")
        sys.exit(1)
