# Orbit overlay · Large ring

The countdown stands on a large dark dial in the middle of the picture, as in the desktop program. The milestone progress is an outer orbit around it. It leads from the milestone reached last to the next one, and a small ring travels along it.

**Fits:** Start, break and talk scenes, where the timer is the main thing on screen. Without the timer page, the open orbit can frame a camera picture. It covers the middle, so it does not suit gameplay.

## Open the mock-up

Open [gallery.html](gallery.html) in a browser, for example with a double click. It needs no server and no network.

- The buttons switch the state, the language and the motion.
- Select a picture to see it full size. In a window of 1920×1080 it has the size of the stream. Escape returns.

The two overlay pages also open on their own, with a transparent background for an OBS browser source of 1920×1080:

| Page | Example address |
| --- | --- |
| [timer.html](timer.html) | `timer.html#state=paused&lang=de` |
| [milestones.html](milestones.html) | `milestones.html#state=reached&lang=de` |

States: `running`, `paused`, `finished`, `reached`, `unavailable`. Languages: `en`, `de`. Without an address part the page shows the running subathon in English. Both pages fit together on one picture.

## What it shows

- **Time left.** The 60 points on the dial are the minutes left in the current hour. The planet stands at the last lit point. The digits show the full time. The ring cannot show a share of the whole subathon, because a subathon has no fixed length.
- **State.** Every state has its own word. Colour is never the only sign.
- **Milestone progress.** The share of the way from the last milestone to the next one, and the points still needed.
- **Server unavailable.** Dashes instead of digits, an empty path and no old value.

**Motion:** the planet moves with the time and its glow breathes slowly while the time runs. A reached milestone fills the path once and sends out one ring of light. With `prefers-reduced-motion` all of this stops, the digits still count, and the planet stays on whole minutes.

All data is invented. The mock-up does not show the states Ready and Grace period, a deficit, the layout after the last milestone, or milestone names.

## Screenshots

Dark picture in English, light picture in German:

![Large ring over a dark picture](dark.jpg)
![Large ring over a light picture](light.jpg)

All five states: running, paused, finished, milestone just reached, server unavailable.

![Large ring in all states](states.jpg)
