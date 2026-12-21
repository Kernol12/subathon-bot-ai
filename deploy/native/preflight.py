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
LAYOUT = json.loads(Path(__file__).with_name("layout.json").read_text())


def check(role, *, uid, gid, lstat, mounted, writable):
    if role not in ("server", "edge") or not uid or not gid:
        return False
    try:
        if role == "server" and not (mounted(DATA) and mounted(KEYS)):
            return False
        for name, (owner, group, permissions) in LAYOUT.items():
            if group not in ("root", role):  # The other service's trees are masked.
                continue
            path = Path(name)
            for parent in reversed(path.parents):
                if str(parent) not in LAYOUT:
                    ancestor = lstat(parent)
                    if (not stat.S_ISDIR(ancestor.st_mode) or ancestor.st_uid != 0
                            or ancestor.st_mode & 0o022):
                        return False

            entry = lstat(path)
            mode = int(permissions, 8)
            if (entry.st_uid != (0 if owner == "root" else uid)
                    or entry.st_gid != (0 if group == "root" else gid)
                    or stat.S_IMODE(entry.st_mode) != mode):
                return False
            # Only directories have search bits in this manifest.
            if mode & 0o100:
                if not stat.S_ISDIR(entry.st_mode):
                    return False
            elif not stat.S_ISREG(entry.st_mode) or entry.st_nlink != 1:
                return False
            if path == KEYS / "credential.key" and entry.st_size != 52:
                return False
            if writable(path) != (owner == role and bool(mode & 0o200)):
                return False
        return True
    except OSError:
        return False


def isolated():
    # Root publishes the verified namespace handle only while access is exclusive.
    handle = Path("/run/subathon.netns")
    return stat.S_ISREG(handle.lstat().st_mode) and handle.samefile("/proc/self/ns/net")


def mounts():
    # ismount() alone misses bind mounts. Compare filesystem-relative paths too,
    # so a bind of a subtree of the release cannot become persistent storage.
    roots = {}
    with open("/proc/self/mountinfo", encoding="ascii", errors="surrogateescape") as table:
        for line in table:
            _, _, device, root, point, *_ = line.split()
            roots[Path(point)] = device, Path(root)

    def backing(path):
        for parent in (path, *path.parents):
            if parent in roots:
                device, root = roots[parent]
                return device, root / path.relative_to(parent)
        raise ValueError("unknown mount")

    # A bind mount can introduce an alias below either root.
    release = [backing(RELEASE)]
    site = [Path(name) for name in LAYOUT if Path(name) != RELEASE]
    storage = [backing(path) for path in site]
    for point, source in roots.items():
        if point != RELEASE and point.is_relative_to(RELEASE):
            release.append(source)
        elif any(root in point.parents for root in site):
            storage.append(source)
    for device, tree in release:
        for other, path in storage:
            if other == device and (path.is_relative_to(tree) or tree.is_relative_to(path)):
                raise ValueError("release alias")
    return roots


def main(role):
    if role not in ("server", "edge"):
        return False
    account = "subathon-" + role
    peer = "subathon-edge" if role == "server" else "subathon-server"
    uid, gid = os.geteuid(), os.getegid()
    if (uid != pwd.getpwnam(account).pw_uid or gid != grp.getgrnam(account).gr_gid
            or uid == pwd.getpwnam(peer).pw_uid or gid == grp.getgrnam(peer).gr_gid
            or set(os.getgroups()) - {gid} or not isolated()):
        return False
    mounted = mounts()
    return check(role, uid=uid, gid=gid, lstat=os.lstat, mounted=mounted.__contains__,
                 writable=lambda path: os.access(path, os.W_OK, effective_ids=True))


if __name__ == "__main__":
    try:
        accepted = len(sys.argv) == 2 and main(sys.argv[1])
    except (KeyError, OSError, ValueError):
        accepted = False
    if not accepted:
        raise SystemExit("native preflight refused")
