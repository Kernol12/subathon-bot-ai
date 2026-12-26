# SPDX-License-Identifier: GPL-3.0-or-later
"""The invented Twitch and StreamElements of a practice copy.

inside.py imports this in the closed area. There is no program, port or file here that controls the
services from outside. Every invented name and ID carries TEST and nothing here is a real credential.
"""
import base64
from datetime import datetime, timezone
import hashlib
import json
import select
import socket
import ssl
import struct
import threading
import time
import urllib.parse

EVENTS, ASTRO = "eventsub.wss.twitch.tv", "astro.streamelements.com"
ADDRESSES = {"id.twitch.tv": "127.0.0.12", "api.twitch.tv": "127.0.0.13", EVENTS: "127.0.0.14",
             ASTRO: "127.0.0.15"}
SERVICE = {EVENTS: "twitch", ASTRO: "se"}
LABEL = {"twitch": "Twitch", "se": "StreamElements"}
CALLBACK = "https://test.example/callback"
SCOPES = ["bits:read", "channel:read:subscriptions"]
WAIT = 10  # seconds for one step of a peer
BOUND = 16384  # bytes of one request head, body or message
KEEPALIVE = 6  # seconds between two signs of life; 10 are promised
CUT = 5  # seconds without new connections after a cut
MAGIC = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"  # RFC 6455, section 1.3

# Placeholders, the same in every start.
CLIENT, CLIENT_PROOF, APP_ACCESS, USER_ACCESS, USER_RENEWAL, CODE, SE_ACCESS = (f"TEST-{what}-" + "0" * 8 for what in (
    "client", "client-proof", "app-access", "user-access", "user-renewal", "code", "se-access"))
USER_ID, LOGIN, ROOM = "TEST-channel-id", "TEST-channel", "TEST-room"

# The four kinds of Twitch support: subscription type and the members of its event.
SUPPORT = {
    "sub": ("channel.subscribe", {"tier": "1000", "is_gift": False}),
    "gift": ("channel.subscription.gift", {"tier": "1000", "total": 5, "is_anonymous": False}),
    "resub": ("channel.subscription.message",
              {"tier": "1000", "cumulative_months": 6, "streak_months": 3, "duration_months": 1}),
    "cheer": ("channel.cheer", {"bits": 100, "is_anonymous": False}),
}
TYPES = tuple(kind for kind, _ in SUPPORT.values())


def refuse():
    raise ValueError("not what the shipped server sends")


class Peer:
    """One accepted connection: a bounded HTTP request, then an answer or a small RFC 6455 server."""

    def __init__(self, sock, host):
        self.sock, self.host, self.buffer = sock, host, b""
        self.io = threading.RLock()  # OpenSSL allows one call at a time for one connection
        self.closing = self.ready = False
        self.session, self.subscriptions, self.enabled = None, {}, 0

    def fill(self, idle=None):
        """Read once more. A quiet connection may stay open only with idle, which runs meanwhile."""
        end = time.monotonic() + WAIT
        while not self.closing:
            with self.io:
                waiting = self.sock.pending()
            if waiting or select.select([self.sock], [], [], 0.5)[0]:
                with self.io:
                    data = self.sock.recv(BOUND)
                if not data:
                    break
                self.buffer += data
                return
            if idle:
                idle()
            elif time.monotonic() >= end:
                break
        raise ConnectionError

    def take(self, size, idle=None):
        while len(self.buffer) < size:
            self.fill(idle)
        data, self.buffer = self.buffer[:size], self.buffer[size:]
        return data

    def request(self):
        """Method, target, headers and body of the one request of this connection."""
        while b"\r\n\r\n" not in self.buffer:
            self.fill() if len(self.buffer) <= BOUND else refuse()
        head, self.buffer = self.buffer.split(b"\r\n\r\n", 1)
        first, *lines = head.decode("ascii").split("\r\n")
        method, target, version = first.split(" ")
        headers = {name.lower(): value.strip() for name, value in (line.split(":", 1) for line in lines)}
        size = headers.get("content-length", "0")
        if (version != "HTTP/1.1" or len(headers) != len(lines) or "transfer-encoding" in headers
                or headers.get("host") not in (self.host, self.host + ":443")
                or not (size.isascii() and size.isdigit()) or int(size) > BOUND):
            refuse()
        return method, target, headers, self.take(int(size))

    def write(self, data):
        with self.io:
            self.sock.sendall(data)

    def reply(self, status, value):
        body = json.dumps(value).encode()
        self.write(f"HTTP/1.1 {status} TEST\r\nContent-Type: application/json\r\n"
                   f"Content-Length: {len(body)}\r\nConnection: close\r\n\r\n".encode() + body)

    def upgrade(self, path):
        """Read and answer the WebSocket request of the shipped client."""
        method, target, headers, body = self.request()
        key = headers.get("sec-websocket-key", "")
        if ((method, target, body) != ("GET", path, b"")
                or headers.get("upgrade", "").lower() != "websocket"
                or "upgrade" not in headers.get("connection", "").lower().replace(" ", "").split(",")
                or headers.get("sec-websocket-version") != "13"
                or len(base64.b64decode(key, validate=True)) != 16):
            refuse()
        accept = base64.b64encode(hashlib.sha1((key + MAGIC).encode()).digest()).decode()
        self.write(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                    f"Sec-WebSocket-Accept: {accept}\r\n\r\n").encode())

    def frame(self, code, data):
        size = bytes([len(data)]) if len(data) < 126 else struct.pack("!BH", 126, len(data))
        self.write(bytes([0x80 | code]) + size + data)

    def text(self, value):
        self.frame(1, json.dumps(value).encode())

    def read_text(self, idle=None):
        """The next whole text message, or None at a close; pings are answered."""
        while True:
            first, second = self.take(2, idle)
            code, size = first & 0x0F, second & 0x7F
            if not first & 0x80 or first & 0x70 or not second & 0x80 or size == 127 or (code > 7 and size > 125):
                refuse()
            if size == 126:
                size = struct.unpack("!H", self.take(2))[0]
            mask = self.take(4)
            data = bytes(byte ^ mask[at % 4] for at, byte in enumerate(self.take(size)))
            if code == 1:
                return data.decode()
            if code == 8:
                self.frame(8, data[:2])
                return None
            if code == 9:
                self.frame(10, data)
            elif code != 10:
                refuse()

    def shut(self):
        """End the connection; the thread that reads it then closes it."""
        self.closing, self.ready = True, False
        with self.io:
            try:
                self.sock.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass


class Services:
    """The four names, their present connections and the owner's commands.

    generation is a number that no earlier start of this copy has used, so no ID comes twice.
    """

    def __init__(self, generation, clock=time.monotonic, utc=lambda: datetime.now(timezone.utc)):
        self.generation, self.clock, self.utc, self.count = generation, clock, utc, 0
        self.lock = threading.RLock()
        self.current = {"twitch": None, "se": None}
        self.blocked = {"twitch": clock(), "se": clock()}
        self.last = None  # service and bytes of the last support that was written in full
        self.listeners, self.slots = [], threading.BoundedSemaphore(16)
        self.failed = False

    def fresh(self, kind):
        with self.lock:
            self.count += 1
            return f"TEST-{kind}-{self.generation}-{self.count}"

    def stamp(self):
        return self.utc().isoformat(timespec="milliseconds").replace("+00:00", "Z")

    def identity(self, method, target, headers, body):
        """Status and body of id.twitch.tv for the grants and the validation that the server uses."""
        if (method, target) == ("GET", "/oauth2/validate") and not body:
            access = headers.get("authorization")
            user = access == "OAuth " + USER_ACCESS
            if user or access == "OAuth " + APP_ACCESS:
                return 200, {"client_id": CLIENT, "login": LOGIN if user else None,
                             "user_id": USER_ID if user else None, "scopes": SCOPES if user else [],
                             "expires_in": 14400}
            return 401, {"status": 401, "message": "TEST invalid access"}
        form = {}
        if ((method, target) == ("POST", "/oauth2/token")
                and headers.get("content-type") == "application/x-www-form-urlencoded"):
            pairs = urllib.parse.parse_qsl(body.decode("ascii"), strict_parsing=True, max_num_fields=5)
            form = dict(pairs) if len(dict(pairs)) == len(pairs) else {}
        client = {"client_id": CLIENT, "client_secret": CLIENT_PROOF}
        if form == client | {"grant_type": "client_credentials"}:
            return 200, {"access_token": APP_ACCESS, "expires_in": 14400, "token_type": "bearer"}
        if form in (client | {"grant_type": "authorization_code", "code": CODE, "redirect_uri": CALLBACK},
                    client | {"grant_type": "refresh_token", "refresh_token": USER_RENEWAL}):
            return 200, {"access_token": USER_ACCESS, "refresh_token": USER_RENEWAL, "expires_in": 14400,
                         "scope": SCOPES, "token_type": "bearer"}
        return 400, {"status": 400, "message": "TEST unknown request"}

    def create(self, peer):
        """One EventSub subscription; the fourth one makes the present Twitch connection ready."""
        method, target, headers, body = peer.request()
        want = json.loads(body)
        kind = want.get("type")
        with self.lock:
            live = self.current["twitch"]
            good = (live is not None and (method, target) == ("POST", "/helix/eventsub/subscriptions")
                    and headers.get("client-id") == CLIENT
                    and headers.get("authorization") == "Bearer " + USER_ACCESS
                    and headers.get("content-type") == "application/json"
                    and kind in TYPES and kind not in live.subscriptions
                    and want == {"type": kind, "version": "1", "condition": {"broadcaster_user_id": USER_ID},
                                 "transport": {"method": "websocket", "session_id": live.session}})
            if good:
                item = {"id": self.fresh("subscription"), "status": "enabled", "type": kind, "version": "1",
                        "cost": 0, "condition": want["condition"], "created_at": self.stamp(),
                        "transport": want["transport"]}
                live.subscriptions[kind] = item
        if not good:
            return peer.reply(400, {"error": "Bad Request", "status": 400, "message": "TEST unknown request"})
        peer.reply(202, {"data": [item], "total": 4, "total_cost": 0, "max_total_cost": 10})
        with self.lock:
            live.enabled += 1
            live.ready = live.enabled == len(TYPES) and self.current["twitch"] is live

    def admitted(self, service):
        return self.clock() >= self.blocked[service]

    def attach(self, service, peer):
        """Make this the present connection of its service; an older one is ended, not reused."""
        with self.lock:
            self.admitted(service) or refuse()
            old, self.current[service] = self.current[service], peer
        if old:
            old.shut()

    def detach(self, service, peer):
        with self.lock:
            if self.current[service] is peer:
                self.current[service] = None

    def metadata(self, kind, **more):
        return {"message_id": self.fresh("message"), "message_type": kind, "message_timestamp": self.stamp()} | more

    def open_twitch(self, peer):
        peer.session = self.fresh("session")
        peer.upgrade("/ws")
        self.attach("twitch", peer)
        peer.text({"metadata": self.metadata("session_welcome"), "payload": {"session": {
            "id": peer.session, "status": "connected", "connected_at": self.stamp(),
            "keepalive_timeout_seconds": 10, "reconnect_url": None}}})

    def twitch(self, peer):
        self.open_twitch(peer)
        due = self.clock() + KEEPALIVE

        def alive():
            nonlocal due
            if self.clock() >= due:
                due += KEEPALIVE
                peer.text({"metadata": self.metadata("session_keepalive"), "payload": {}})
        peer.read_text(alive)  # the server never sends a message here: any text ends the connection

    def open_astro(self, peer):
        peer.upgrade("/")
        self.attach("se", peer)
        peer.text({"id": self.fresh("frame"), "ts": self.stamp(), "type": "welcome",
                   "message": "TEST welcome", "data": {"client_id": self.fresh("client")}})

    def subscribe(self, peer, text):
        """The one subscription of the server; only the right one makes the connection ready."""
        want = json.loads(text)
        nonce = want.get("nonce")
        good = (not peer.ready and isinstance(nonce, str) and nonce != ""
                and want == {"type": "subscribe", "nonce": nonce, "data": {
                    "topic": "channel.tips", "token": SE_ACCESS, "token_type": "jwt"}})
        answer = {"id": self.fresh("frame"), "ts": self.stamp(), "type": "response", "nonce": nonce}
        if not good:
            return peer.text(answer | {"error": "err_bad_request", "data": {"message": "TEST refused"}})
        peer.text(answer | {"data": {"message": "TEST subscribed", "topic": "channel.tips", "room": ROOM}})
        with self.lock:
            peer.ready = self.current["se"] is peer

    def astro(self, peer):
        self.open_astro(peer)
        while (text := peer.read_text(lambda: None)) is not None:
            self.subscribe(peer, text)

    def notification(self, peer, word):
        kind, members = SUPPORT[word]
        event = {"broadcaster_user_id": USER_ID, "broadcaster_user_login": LOGIN,
                 "broadcaster_user_name": LOGIN, "user_id": "TEST-viewer-id", "user_login": "TEST-viewer",
                 "user_name": "TEST-viewer", **members}
        return {"metadata": self.metadata("notification", subscription_type=kind, subscription_version="1"),
                "payload": {"subscription": peer.subscriptions[kind], "event": event}}

    def tip(self):
        now = self.stamp()
        return {"id": self.fresh("frame"), "ts": now, "type": "message", "topic": "channel.tips", "room": ROOM,
                "data": {"_id": self.fresh("tip"), "channel": ROOM, "provider": "TEST-provider",
                         "status": "success", "approved": "allowed", "createdAt": now,
                         "transactionId": self.fresh("payment"),
                         "donation": {"amount": 5, "currency": "EUR", "message": "TEST tip",
                                      "user": {"username": "TEST-viewer"}}}}

    def send(self, service, make):
        """Write one support message; make gives its bytes for the ready connection."""
        with self.lock:
            peer = self.current[service]
            if peer is None or not peer.ready:
                return f"{LABEL[service]} is not connected: nothing was sent."
            data = make(peer)
            try:
                peer.frame(1, data)
            except OSError:
                self.detach(service, peer)
                peer.shut()
                return f"{LABEL[service]} lost its connection: not sent in full. It is not sent again by itself."
            self.last = service, data
        return f"sent to the server by the TEST {LABEL[service]}. Look at the program to see what counted."

    def cut(self, service):
        with self.lock:
            peer = self.current[service]
            if peer is None or not peer.ready:
                return f"{LABEL[service]} is not connected: nothing was cut."
            self.blocked[service] = self.clock() + CUT
            self.current[service] = None
        peer.shut()
        return f"{LABEL[service]} is cut off for {CUT} seconds. Then the server connects again by itself."

    def command(self, word):
        """Run one command and return its answer, or None for an unknown one."""
        if word in SUPPORT:
            return self.send("twitch", lambda peer: json.dumps(self.notification(peer, word)).encode())
        if word == "tip":
            return self.send("se", lambda peer: json.dumps(self.tip()).encode())
        if word == "repeat":
            if self.last is None:
                return "Nothing was sent since this start, so there is nothing to repeat."
            service, data = self.last
            return "Again: " + self.send(service, lambda peer: data)
        if word in ("cut twitch", "cut se"):
            return self.cut(word.removeprefix("cut "))
        return None

    def start(self, folder):
        """Bind all four names, then serve them; folder holds NAME.pem and NAME.key."""
        for host, address in ADDRESSES.items():
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(folder / f"{host}.pem", folder / f"{host}.key")
            context.set_alpn_protocols(["http/1.1"])
            self.listeners.append((host, socket.create_server((address, 443)), context))
        for item in self.listeners:
            threading.Thread(target=self.accept, args=item, daemon=True).start()

    def accept(self, host, listener, context):
        while True:
            try:
                raw = listener.accept()[0]
            except OSError:  # ends the whole practice
                self.failed = True
                return
            if (host in SERVICE and not self.admitted(SERVICE[host])) or not self.slots.acquire(blocking=False):
                raw.close()
                continue
            threading.Thread(target=self.serve, args=(host, raw, context), daemon=True).start()

    def serve(self, host, raw, context):
        peer = None
        try:
            raw.settimeout(WAIT)
            peer = Peer(context.wrap_socket(raw, server_side=True), host)
            if host == "id.twitch.tv":
                peer.reply(*self.identity(*peer.request()))
            else:
                {"api.twitch.tv": self.create, EVENTS: self.twitch, ASTRO: self.astro}[host](peer)
        except (OSError, ValueError, AttributeError):
            pass  # this connection ends; the server decides when it tries again
        finally:
            if peer and host in SERVICE:
                self.detach(SERVICE[host], peer)
            (peer.sock if peer else raw).close()
            self.slots.release()

    def stop(self):
        """End the present connections; the listeners end with the process, right after this."""
        for peer in filter(None, tuple(self.current.values())):
            peer.shut()
