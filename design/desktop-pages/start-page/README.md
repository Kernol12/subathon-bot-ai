# Version 3: start page with the timer

The app opens on the timer with the six other pages circling it as planets, and each page is one calm column with a single step at a time.

Open it from the repository root:

```sh
/usr/lib/qt6/bin/qml design/desktop-pages/start-page/Main.qml
```

The dark strip at the bottom belongs to the preview, not to the design. [index.md](../index.md) explains it.

## How it works

- Every planet already says the most important thing about its page, such as "Both connected".
- The way back is always at the top left. The time left at the top, or Escape, also leads back.
- Going from one page to another always passes the start page; that is one click more than in the other versions.
- Language and appearance are behind the round button at the top right.
- The smallest window is 1080 × 700.

## The pages

| English, Light | German, Dark |
| --- | --- |
| ![Timer · running](screenshots/timer-running-en-light.webp) | ![Timer · running, German](screenshots/timer-running-de-dark.webp) |
| ![Milestones · list](screenshots/milestones-en-light.webp) | ![Milestones · list, German](screenshots/milestones-de-dark.webp) |
| ![Connections · all connected](screenshots/connections-en-light.webp) | ![Connections · all connected, German](screenshots/connections-de-dark.webp) |
| ![Overlay links · no longer shown](screenshots/links-en-light.webp) | ![Overlay links · no longer shown, German](screenshots/links-de-dark.webp) |
| ![Settings · overview](screenshots/settings-en-light.webp) | ![Settings · overview, German](screenshots/settings-de-dark.webp) |
| ![Exchange rates · up to date](screenshots/rates-en-light.webp) | ![Exchange rates · up to date, German](screenshots/rates-de-dark.webp) |
| ![Users · people and roles](screenshots/users-en-light.webp) | ![Users · people and roles, German](screenshots/users-de-dark.webp) |

## All screens

- [Timer · ready](screenshots/timer-ready-en-light.webp)
- [Timer · running](screenshots/timer-running-en-light.webp) · [German, Dark](screenshots/timer-running-de-dark.webp)
- [Timer · paused](screenshots/timer-paused-en-light.webp)
- [Timer · finished](screenshots/timer-finished-en-light.webp)
- [Milestones · list](screenshots/milestones-en-light.webp) · [German, Dark](screenshots/milestones-de-dark.webp)
- [Milestones · change a target](screenshots/target-en-light.webp)
- [Milestones · form with an error](screenshots/target-error-en-light.webp)
- [Milestones · new target already reached](screenshots/target-reached-en-light.webp)
- [Milestones · complete by hand](screenshots/complete-en-light.webp)
- [Connections · all connected](screenshots/connections-en-light.webp) · [German, Dark](screenshots/connections-de-dark.webp)
- [Connections · not connected, failed](screenshots/connections-trouble-en-light.webp)
- [Connections · connect a service](screenshots/connect-en-light.webp)
- [Overlay links · none yet, revoked](screenshots/links-none-en-light.webp)
- [Overlay links · new link, copy once](screenshots/links-fresh-en-light.webp)
- [Overlay links · no longer shown](screenshots/links-en-light.webp) · [German, Dark](screenshots/links-de-dark.webp)
- [Overlay links · replace?](screenshots/links-replace-en-light.webp)
- [Settings · overview](screenshots/settings-en-light.webp) · [German, Dark](screenshots/settings-de-dark.webp)
- [Settings · lower the maximum](screenshots/settings-cap-en-light.webp)
- [Settings · at zero](screenshots/settings-end-en-light.webp)
- [Settings · interruptions](screenshots/settings-breaks-en-light.webp)
- [Settings · rules](screenshots/settings-rules-en-light.webp)
- [Exchange rates · up to date](screenshots/rates-en-light.webp) · [German, Dark](screenshots/rates-de-dark.webp)
- [Exchange rates · manual rate](screenshots/rates-manual-en-light.webp)
- [Exchange rates · request failed](screenshots/rates-failed-en-light.webp)
- [Users · people and roles](screenshots/users-en-light.webp) · [German, Dark](screenshots/users-de-dark.webp)
- [Users · invite](screenshots/invite-en-light.webp)
- [Users · invitation link](screenshots/invited-en-light.webp)
- [Users · signed-in sessions](screenshots/sessions-en-light.webp)
- [Users · changes](screenshots/changes-en-light.webp)
- [Server not reachable · timer](screenshots/server-lost-timer-en-light.webp)
- [Server not reachable · milestones](screenshots/server-lost-en-light.webp) · [German, Dark](screenshots/server-lost-de-dark.webp)
- [Page not allowed](screenshots/denied-en-light.webp)
