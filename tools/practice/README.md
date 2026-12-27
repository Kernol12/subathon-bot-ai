# Practice with invented support

This tool runs the unchanged server, the desktop program and OBS in one closed area on your Linux computer. The
area has no network; it shares only your display and its clipboard. Twitch and StreamElements in it are invented,
and so are the accounts, viewers and support (`TEST`).
Use it to see what a sub, a gift, a resub, a cheer or a tip does before you go live. It is for practice only and
no example of a real installation. It proves our side only: the check with the real services (#1752) stays open.

## Prepare once

You need Python 3.12, bubblewrap, OpenSSL, the NSS tools (`certutil`), OBS Studio with its Browser source and a
Wayland desktop. Make a private folder outside the checkout (`mkdir -m 700 practice`). The builder puts a
folder `staging` into it, built from this exact, unchanged checkout:

| In `staging/` | Content |
| --- | --- |
| `REVISION` | the output of `git rev-parse HEAD` in the checkout |
| `bin/subathon-server`, `bin/deployment.release` | the native server and the record that its build places beside it |
| `bin/subathon_desktop` | the desktop program |
| `bin/caddy` | the official `caddy_2.10.2_linux_amd64.tar.gz` of github.com/caddyserver/caddy, unpacked; the sum of the program stands in the table of `deploy/native/README.md` under `edge_artifact` |
| `server/plugins` | `sqldrivers/libqsqlite.so`, `tls/libqopensslbackend.so` |
| `desktop/plugins` | `platforms/libqwayland.so`, `wayland-shell-integration/libxdg-shell.so`, `wayland-decoration-client/libbradient.so`, `tls/libqopensslbackend.so` |
| `desktop/qml` | the QML modules `QtQuick`, `QtQuick/Controls/Basic`, `QtQuick/Templates`, `QtQml`, `QtQml/Models`, `QtQml/WorkerScript` and `QML` |
| `server/lib`, `desktop/lib` | the libraries of these programs, plugins and modules, see below |
| `SHA256SUMS` | the list of all other files, made last |

Build both programs in the checkout. `QT` is the folder of Qt 6.12, `DROGON` and `SODIUM` are those of the two
libraries, and `BUILD` is any folder for the output:

    cmake --preset api-host-native-debug -B BUILD/host -DSUBATHON_ACCEPTANCE_SUITES="api-host-native;account-capture" -DSUBATHON_DROGON_ROOT=DROGON -DSUBATHON_SODIUM_ROOT=SODIUM -DCMAKE_PREFIX_PATH=QT -DFETCHCONTENT_FULLY_DISCONNECTED=ON
    cmake --build BUILD/host --target subathon_server
    cmake --preset sqlite-reference-capture-debug -B BUILD/desktop -DSUBATHON_ACCEPTANCE_SUITES=desktop-client -DSUBATHON_SODIUM_ROOT=SODIUM -DCMAKE_PREFIX_PATH=QT -DFETCHCONTENT_FULLY_DISCONNECTED=ON
    cmake --build BUILD/desktop --target subathon_desktop

The server has its Twitch and StreamElements parts if `grep -c SUBATHON_SERVER_PROVIDERS BUILD/host/build.ninja` does
not print 0. Find the libraries with `LD_LIBRARY_PATH=QT/lib ldd FILE` for both programs, every plugin and every `.so`
in the QML modules, and copy those that are not below `/usr`. Without `LD_LIBRARY_PATH`, `ldd` can silently show
another Qt of the computer, and libraries are missing later. A debug build needs about 460 MB in `staging` and as much
again for each copy.

Programs must be executable. A library may have other names as links to a file in the same folder; every other
link is refused. Make the list inside `staging`:

    find . ! -type d ! -name SHA256SUMS -printf '%P\n' | sort | xargs -d '\n' sha256sum > SHA256SUMS

Then run `python3 CHECKOUT/tools/practice/prepare.py` in the private folder, with the path of your checkout. It
makes the folder `TEST-practice`. A new version of the program needs a new practice copy; the old copy keeps its own data.

## Every day

1. In `TEST-practice`, run `./try start`. The first start takes longer and shows a setup code.
2. In the desktop program, connect to `https://test.example`. The first time, use the setup code to create a
   TEST owner with a new password, save the recovery codes in a private place and confirm them. Sign in, open
   Timer and press Start.
3. Wait until Connections shows both services as connected. Make a link for the timer and one for the progress.
4. Type `b` to open OBS and cancel its first setup window. Add two Browser sources, 1920 wide and 1080 high, paste
   one link into each, then close both links in the desktop program: each is shown only once.
5. Type one command per line in the terminal. Wait for the line with the commands before you type. What you type
   earlier is normally thrown away. A line sent at the last moment can still count, as simulated support in this
   copy only.

| Command | Effect |
| --- | --- |
| `sub`, `gift`, `resub`, `cheer` | each adds one minute and one point |
| `tip` | a tip of 5 EUR; a server without #1587 only records it, a server with #1587 counts it the same way |
| `repeat` | sends the last support of this start again; it must not count twice |
| `cut twitch`, `cut se` | cuts one connection for five seconds; the server connects again by itself |
| `b`, `c` | opens OBS; asks for a new setup code, if the first one has ended before you made the TEST owner |

"Sent" means that the message was written to the connection, not that it counted. Look at the program to see that.
The targets are 5, 20 and 100 points. The bar starts again at 0 % at 5 and 20 points. At 100 points it stays full.
Ctrl+C, Ctrl+D or `./try stop` in another terminal ends everything. The next `./try start` goes on with the same data
and the same links; the time stands still in between. Connect and sign in again; the line about the setup code is
only for a copy without an owner.

## Keep private, keep and delete

Do not show the terminal, the setup code, the password, the recovery codes or the overlay links in a stream or a
picture, and do not copy anything private while the practice runs, because it shares the clipboard. All data stay
in `TEST-practice/state` until you delete the copy. After 365 days its certificates end and you need a new copy.
To delete it, run `./try remove`: it names recordings and files that it does not know, asks once and then deletes
everything in the copy, also what it did not name. Copy what you want to keep to another place first. Never delete a
running copy by hand.
