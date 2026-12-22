# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the service's view of a provisioned site without opening any key."""
import grp
import json
import os
from pathlib import Path
import pwd
import stat
import sys

RELEASE = Path("/opt/subathon")
DATA = Path("/var/lib/subathon")
KEYS = Path("/etc/subathon/keys")
RECORD = Path("/etc/subathon/server/deployment/record")
NETNS = Path("/run/subathon.netns")
MOUNTINFO = Path("/proc/self/mountinfo")
MANIFEST = Path(__file__).with_name("layout.json")
try:
    LAYOUT = json.loads(MANIFEST.read_text())
except (OSError, ValueError):
    raise SystemExit(f"native preflight refused: layout {MANIFEST}") from None


def check(role, *, uid, gid, lstat, mounted, writable, report=None, open_record=os.open):
    """Return a bool. An optional reporter receives only the first predicate and path."""
    def fail(reason, path=None):
        if report is not None:
            report(reason, path)
        return False

    if role not in ("server", "edge"):
        return fail("role")
    if not uid or not gid:
        return fail("identity")
    try:
        if role == "server":
            for path in (DATA, KEYS):
                if not mounted(path):
                    return fail("mount", path)
        files = {}
        for name, (owner, group, permissions) in LAYOUT.items():
            if group not in ("root", role):  # The other service's trees are masked.
                continue
            for path in reversed(Path(name).parents):
                if str(path) not in LAYOUT:
                    ancestor = lstat(path)
                    if (not stat.S_ISDIR(ancestor.st_mode) or ancestor.st_uid != 0
                            or ancestor.st_mode & 0o022):
                        return fail("ancestor", path)

            path = Path(name)
            entry = lstat(path)
            mode = int(permissions, 8)
            if entry.st_uid != (0 if owner == "root" else uid):
                return fail("owner", path)
            if entry.st_gid != (0 if group == "root" else gid):
                return fail("group", path)
            if stat.S_IMODE(entry.st_mode) != mode:
                return fail("mode", path)
            # Only directories have search bits in this manifest.
            if mode & 0o100:
                if not stat.S_ISDIR(entry.st_mode):
                    return fail("directory", path)
            elif not stat.S_ISREG(entry.st_mode):
                return fail("file", path)
            elif entry.st_nlink != 1:
                return fail("links", path)
            else:
                files[path] = entry
            if path == KEYS / "credential.key" and entry.st_size != 52:
                return fail("size", path)
            # The server owns the 0700 parent, but ProtectSystem=strict keeps /etc read-only.
            can_write = owner == role and bool(mode & 0o200) and path != RECORD.parent
            if writable(path) != can_write:
                return fail("access", path)

        if role == "server":
            # Check every file before opening the record, including possible bind aliases.
            path = RECORD
            entry = files.get(path)
            if entry is None or not 0 < entry.st_size <= 12288:
                return fail("size", path)
            if any(os.path.samestat(entry, other) for p, other in files.items() if p != path):
                return fail("alias", path)
            flags = os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK | os.O_NOCTTY
            with os.fdopen(open_record(path, flags), "rb") as record:
                if not os.path.samestat(entry, os.fstat(record.fileno())):
                    return fail("changed", path)
                data = record.read(entry.st_size + 1)
            if len(data) != entry.st_size:
                return fail("changed", path)
            if b"<required>" in data:
                return fail("placeholder", path)
        return True
    except OSError:
        return fail("lookup", path)


def isolated():
    # Root publishes the verified namespace handle only while access is exclusive.
    return stat.S_ISREG(NETNS.lstat().st_mode) and NETNS.samefile("/proc/self/ns/net")


class MountRefusal(ValueError):
    """Only a fixed predicate and the affected site path."""


def mounts():
    # ismount() alone misses bind mounts. Compare filesystem-relative paths too,
    # so a bind of a subtree of the release cannot become persistent storage.
    roots = {}
    with open(MOUNTINFO, encoding="ascii", errors="surrogateescape") as table:
        for line in table:
            _, _, device, root, point, *_ = line.split()
            roots[Path(point)] = device, Path(root)

    def backing(path):
        for parent in (path, *path.parents):
            if parent in roots:
                device, root = roots[parent]
                return device, root / path.relative_to(parent)
        raise MountRefusal("mount", path)

    # A bind mount can introduce an alias below either root.
    release = [backing(RELEASE)]
    site = [Path(name) for name in LAYOUT if Path(name) != RELEASE]
    storage = [(path, backing(path)) for path in site]
    for point, source in roots.items():
        if point != RELEASE and point.is_relative_to(RELEASE):
            release.append(source)
        elif any(root in point.parents for root in site):
            storage.append((point, source))
    for device, tree in release:
        for point, (other, path) in storage:
            if other == device and (path.is_relative_to(tree) or tree.is_relative_to(path)):
                raise MountRefusal("alias", point)
    return roots


def refuse(reason, path=None):
    suffix = f" {path}" if path is not None else ""
    print(f"native preflight refused: {reason}{suffix}", file=sys.stderr)
    return False


def main(role):
    if role not in ("server", "edge"):
        return refuse("role")
    account = "subathon-" + role
    peer = "subathon-edge" if role == "server" else "subathon-server"
    uid, gid = os.geteuid(), os.getegid()
    try:
        if uid != pwd.getpwnam(account).pw_uid or gid != grp.getgrnam(account).gr_gid:
            return refuse("account")
        if uid == pwd.getpwnam(peer).pw_uid or gid == grp.getgrnam(peer).gr_gid:
            return refuse("peer")
        if set(os.getgroups()) - {gid}:
            return refuse("groups")
    except (KeyError, OSError):
        return refuse("identity")
    try:
        if not isolated():
            return refuse("namespace", NETNS)
    except OSError:
        return refuse("lookup", NETNS)
    try:
        mounted = mounts()
    except MountRefusal as error:
        return refuse(*error.args)
    except (OSError, ValueError):
        return refuse("mounts", MOUNTINFO)
    return check(role, uid=uid, gid=gid, lstat=os.lstat, mounted=mounted.__contains__,
                 writable=lambda path: os.access(path, os.W_OK, effective_ids=True),
                 report=refuse)


if __name__ == "__main__":
    try:
        accepted = main(sys.argv[1]) if len(sys.argv) == 2 else refuse("arguments")
    except (KeyError, OSError, ValueError):
        accepted = refuse("layout", MANIFEST)
    if not accepted:
        raise SystemExit(1)
