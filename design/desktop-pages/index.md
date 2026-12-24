# Desktop pages after the sign-in

Three clickable designs for issue #1650, all in the same plain look. They differ in the menu and in how a page is
laid out. They are drafts to choose from, not product code, and nothing in the product uses them.

| Version | Idea | Open from the repository root |
| --- | --- | --- |
| [Version 1: menu at the side](side-menu/README.md) | The menu is always visible at the left, and every page is a list with its details beside it. | `/usr/lib/qt6/bin/qml design/desktop-pages/side-menu/Main.qml` |
| [Version 2: menu along the top](top-menu/README.md) | The menu is one slim bar along the top, and every page uses the full width to show everything at once. | `/usr/lib/qt6/bin/qml design/desktop-pages/top-menu/Main.qml` |
| [Version 3: start page with the timer](start-page/README.md) | The app opens on the timer with a button for each of the six other pages beside it, and each page is one calm column with a single step at a time. | `/usr/lib/qt6/bin/qml design/desktop-pages/start-page/Main.qml` |

| Side | Top | Start page |
| --- | --- | --- |
| ![Version 1](side-menu/screenshots/timer-running-en-dark.webp) | ![Version 2](top-menu/screenshots/timer-running-en-dark.webp) | ![Version 3](start-page/screenshots/timer-running-en-dark.webp) |

## The look

- Flat charcoal or light grey, thin outlines with small round corners, system fonts and a bold time.
- One gradient from cyan to purple marks progress and the main button. The dial shows the time left as a share of the
  maximum of 12 hours; the bar shows the way to the next milestone.
- A single cyan marks what is chosen or switched on. Green, amber and red only report a state, and the
  page also says it in words.

## What every version shows

- **Before the pages:** connecting to a server and signing in.
- **Timer:** ready, running, paused and finished, with Start, Pause and Resume.
- **Milestones:** reached and next, the progress, changing a target (also with an error, and with a target that is
  already reached), and completing one by hand with Run, Defer or Skip.
- **Connections:** Twitch and StreamElements connected, not connected and failed, and the form to connect them.
- **Overlay links:** make, copy once, replace and revoke, and the state after a link can no longer be shown.
- **Settings:** time limits, what happens at zero, interruptions and the rules.
- **Exchange rates:** source, date of the newest rates, a manual rate and a failed request.
- **Users:** people and roles, an invitation, signed-in sessions and the list of changes.
- **On any page:** the server does not answer, and a page that the signed-in person may not use.

## Looking around

Click through the pages, or use the dark strip at the bottom, which is not part of the design:

| Key | Effect |
| --- | --- |
| Right, Left | next or previous of the 34 prepared screens |
| Home, End | first or last screen |
| L | English or German |
| T | Light or Dark |
| S | server answers or not |

The keys do nothing while you type in a field.

## Good to know

- All data is invented. Links and access data say that they are not real, and nothing is sent or saved.
- The time stands still. The timer, connections and links change their state when you use them; most other forms
  only close when you save.
- The versions share the folder [shared](shared), so open them from a full checkout.
- To make a picture: `/usr/lib/qt6/bin/qml design/desktop-pages/side-menu/Main.qml -- shots=<folder> size=1080x700 milestones:de:dark`.
  The names of the screens are in `shared/Mock.qml`.
