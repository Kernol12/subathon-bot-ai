# Version 3: start page with the timer

The app opens on the timer with a button for each of the six other pages beside it, and each page is one calm column with a single step at a time.

Open it from the repository root:

```sh
/usr/lib/qt6/bin/qml design/desktop-pages/start-page/Main.qml
```

The dark strip at the bottom belongs to the preview, not to the design. [index.md](../index.md) explains it.

## How it works

- Every button already says the most important thing about its page, such as "Both connected".
- The way back is always at the top left. The time left at the top leads straight to the timer; Escape goes back one step.
- Going from one page to another always passes the start page; that is one click more than in the other versions.
- Language, appearance and "Sign out" are behind the name at the top right.
- The smallest window is 940 × 600.

## The pages

| English, Dark | German, Light |
| --- | --- |
| ![Before the pages · sign in](screenshots/sign-in-en-dark.webp) | ![Before the pages · sign in, German](screenshots/sign-in-de-light.webp) |
| ![Timer · running](screenshots/timer-running-en-dark.webp) | ![Timer · running, German](screenshots/timer-running-de-light.webp) |
| ![Milestones · list](screenshots/milestones-en-dark.webp) | ![Milestones · list, German](screenshots/milestones-de-light.webp) |
| ![Connections · all connected](screenshots/connections-en-dark.webp) | ![Connections · all connected, German](screenshots/connections-de-light.webp) |
| ![Overlay links · no longer shown](screenshots/links-en-dark.webp) | ![Overlay links · no longer shown, German](screenshots/links-de-light.webp) |
| ![Settings · overview](screenshots/settings-en-dark.webp) | ![Settings · overview, German](screenshots/settings-de-light.webp) |
| ![Exchange rates · up to date](screenshots/rates-en-dark.webp) | ![Exchange rates · up to date, German](screenshots/rates-de-light.webp) |
| ![Users · people and roles](screenshots/users-en-dark.webp) | ![Users · people and roles, German](screenshots/users-de-light.webp) |

## All screens

- [Before the pages · connect to the server](screenshots/connect-server-en-dark.webp)
- [Before the pages · sign in](screenshots/sign-in-en-dark.webp) · [German, Light](screenshots/sign-in-de-light.webp)
- [Timer · ready](screenshots/timer-ready-en-dark.webp)
- [Timer · running](screenshots/timer-running-en-dark.webp) · [German, Light](screenshots/timer-running-de-light.webp)
- [Timer · paused](screenshots/timer-paused-en-dark.webp)
- [Timer · finished](screenshots/timer-finished-en-dark.webp)
- [Milestones · list](screenshots/milestones-en-dark.webp) · [German, Light](screenshots/milestones-de-light.webp)
- [Milestones · change a target](screenshots/target-en-dark.webp)
- [Milestones · form with an error](screenshots/target-error-en-dark.webp)
- [Milestones · new target already reached](screenshots/target-reached-en-dark.webp)
- [Milestones · complete by hand](screenshots/complete-en-dark.webp)
- [Connections · all connected](screenshots/connections-en-dark.webp) · [German, Light](screenshots/connections-de-light.webp)
- [Connections · not connected, failed](screenshots/connections-trouble-en-dark.webp)
- [Connections · connect a service](screenshots/connect-en-dark.webp)
- [Overlay links · none yet, revoked](screenshots/links-none-en-dark.webp)
- [Overlay links · new link, copy once](screenshots/links-fresh-en-dark.webp)
- [Overlay links · no longer shown](screenshots/links-en-dark.webp) · [German, Light](screenshots/links-de-light.webp)
- [Overlay links · replace?](screenshots/links-replace-en-dark.webp)
- [Settings · overview](screenshots/settings-en-dark.webp) · [German, Light](screenshots/settings-de-light.webp)
- [Settings · lower the maximum](screenshots/settings-cap-en-dark.webp)
- [Settings · at zero](screenshots/settings-end-en-dark.webp)
- [Settings · interruptions](screenshots/settings-breaks-en-dark.webp)
- [Settings · rules](screenshots/settings-rules-en-dark.webp)
- [Exchange rates · up to date](screenshots/rates-en-dark.webp) · [German, Light](screenshots/rates-de-light.webp)
- [Exchange rates · manual rate](screenshots/rates-manual-en-dark.webp)
- [Exchange rates · request failed](screenshots/rates-failed-en-dark.webp)
- [Users · people and roles](screenshots/users-en-dark.webp) · [German, Light](screenshots/users-de-light.webp)
- [Users · invite](screenshots/invite-en-dark.webp)
- [Users · invitation link](screenshots/invited-en-dark.webp)
- [Users · signed-in sessions](screenshots/sessions-en-dark.webp)
- [Users · changes](screenshots/changes-en-dark.webp)
- [Server not reachable · timer](screenshots/server-lost-timer-en-dark.webp)
- [Server not reachable · milestones](screenshots/server-lost-en-dark.webp) · [German, Light](screenshots/server-lost-de-light.webp)
- [Page not allowed](screenshots/denied-en-dark.webp)
