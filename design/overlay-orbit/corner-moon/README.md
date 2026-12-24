# Orbit overlay · Corner moon

A small, pale moon in the upper right corner. It uses the light Orbit colours, so it looks different from the other two. Hours and minutes are large, and the seconds stand below them. The milestone progress is a bowl of points under the moon. Each point is a tenth of the way to the next milestone.

**Fits:** Gameplay and camera scenes that need most of the picture. It is the smallest version, so its milestone text is hard to read on a very small player.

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

- **Time left.** The 60 points around the moon are the minutes left in the current hour. The planet stands at the last lit point. The digits show the full time. The ring cannot show a share of the whole subathon, because a subathon has no fixed length.
- **State.** Every state has its own word. Colour is never the only sign.
- **Milestone progress.** The share of the way from the last milestone to the next one, and the points still needed.
- **Server unavailable.** Dashes instead of digits, an empty path and no old value.

**Motion:** the planet moves with the time and its glow breathes slowly while the time runs. A reached milestone fills the path once and sends out one ring of light. With `prefers-reduced-motion` all of this stops, the digits still count, and the planet stays on whole minutes.

All data is invented. The mock-up does not show the states Ready and Grace period, a deficit, the layout after the last milestone, or milestone names.

## Screenshots

Dark picture in English, light picture in German:

![Corner moon over a dark picture](dark.jpg)
![Corner moon over a light picture](light.jpg)

All five states: running, paused, finished, milestone just reached, server unavailable.

![Corner moon in all states](states.jpg)
