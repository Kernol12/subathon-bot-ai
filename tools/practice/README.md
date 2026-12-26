# Practice with invented support

This tool runs the unchanged server, the desktop program and OBS in one closed area on your Linux computer. The
area has no network. Twitch and StreamElements in it are invented, and so are all names and accounts (`TEST`).
Use it to see what a sub, a gift, a resub, a cheer or a tip does before you go live. It is for practice only and
no example of a real installation. It proves our side only: the check with the real services (#1752) stays open.

## Prepare once

You need Python 3.12, bubblewrap, OpenSSL, the NSS tools (`certutil`), OBS Studio with its Browser source and a
Wayland desktop. Make a private folder outside the checkout (`mkdir -m 700 practice`). The builder puts a
folder `staging` into it, built from this exact, unchanged checkout:

| In `staging/` | Content |
| --- | --- |
| `REVISION` | the output of `git rev-parse HEAD` in the checkout |
| `bin/subathon-server`, `bin/deployment.release` | the native server with its providers and the record beside it ([how](../../deploy/native/README.md)) |
| `bin/subathon_desktop` | the desktop program ([how](../../desktop/README.md)) |
| `bin/caddy` | the official Caddy 2.10.2 for Linux amd64 |
| `server/lib`, `server/plugins` | libraries of the server; plugins `sqldrivers/libqsqlite.so` and `tls/libqopensslbackend.so` |
| `desktop/lib`, `desktop/plugins`, `desktop/qml` | the same for the desktop program, with its Wayland plugins and QML modules |
| `SHA256SUMS` | the list of all other files, made last |

Programs must be executable. A library may have other names as links to a file in the same folder; every other
link is refused. Make the list inside `staging`:

    find . ! -type d ! -name SHA256SUMS -printf '%P\n' | sort | xargs -d '\n' sha256sum > SHA256SUMS

Then run `python3 CHECKOUT/tools/practice/prepare.py` in the private folder, with the path of your checkout. It
makes the folder `TEST-practice`. A new version of the program needs a new practice copy; the old copy keeps its own data.

## Every day

1. In `TEST-practice`, run `./try start`. The first start takes longer and shows a setup code.
2. In the desktop program, connect to `https://test.example`. The first time, use the setup code to create a
   TEST owner with a new password. Sign in, open Timer and press Start.
3. Wait until Connections shows both services as connected. Make overlay links and type `b` to open OBS.
4. Type one command per line in the terminal:

| Command | Effect |
| --- | --- |
| `sub`, `gift`, `resub`, `cheer` | each adds one minute and one point |
| `tip` | a tip of 5 EUR; a server without #1587 only records it, a server with #1587 counts it the same way |
| `repeat` | sends the last message again; it must not count twice |
| `cut twitch`, `cut se` | cuts one connection for five seconds; the server connects again by itself |
| `b`, `c` | opens OBS; shows a new setup code |

"Sent" means that the server got the message. Look at the program to see what counted.
Ctrl+C, or `./try stop` in another terminal, ends everything. The next `./try start` goes on with the same data.

## Keep private, keep and delete

Do not show the terminal, the setup code, the password or the overlay links in a stream or a picture. All data stay
in `TEST-practice/state` until you delete the copy. After 365 days its certificates end and you need a new copy.
To delete it, run `./try remove`: it lists your own files and recordings in the copy and asks before it deletes
them with everything else. Copy what you want to keep to another place first. Never delete a running copy by hand.
