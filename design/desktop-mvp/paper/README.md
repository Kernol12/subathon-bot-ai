# Paper · Illustrated broadsheet

Serif numerals, double rules and coral buttons share a warm paper background. The sun closes its eyes when the timer pauses. A text label always identifies the timer state.

## Open the mock-up

Run this from the repository root with the Qt 6 QML runtime. No build is needed.

```sh
qml6 design/desktop-mvp/paper/Main.qml
```

The window opens on the running timer. Use the bottom preview strip or the keyboard.

| Key | Preview |
| --- | --- |
| Left / Right | Browse all 13 states, including errors |
| Home | Start at the server address |
| End | Show the unavailable server |
| L | Switch between English and German |
| T | Switch between Light and Dark |

Select **Connect** to see the connection in progress, followed by first-time setup. Use the form buttons to continue through local credentials, recovery codes and login. Use the arrows to hold the connecting screen or inspect a failure. **Start**, **Pause** and **Resume** switch between still examples.

Fields are illustrations. The preview accepts no credentials, makes no connections and saves no recovery codes.

## Screenshots

The top row shows the running timer and recovery codes. The bottom row shows owner login and the paused timer.

![Paper in English and German across both themes](preview.png)
