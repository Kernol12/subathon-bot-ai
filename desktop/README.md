# Desktop module

Qt Quick/QML Windows/Linux x86-64 management, full scene editor and native capturable output. No shared browser renderer or service credentials. English/German and Light/Dark/System. Wayland/KDE reference; other environments retain documented support policy.

DESKTOP-001A (#1154) provides the first slice, exercised only against an in-process fake
server (the handshake is simulated, not live):

- `include/subathon/desktop/`: the api.v1 negotiate client, the connection, appearance and
  language models (Qt Core only).
- `qml/`: the `Subathon.Desktop` Qt Quick shell module (window, connection status,
  appearance choice), labelled through `qsTrId` from `localization/messages.json`.
- The catalogs are compiled at build time from `localization/generated/qt/*.ts` and
  embedded under `:/i18n`.

On Linux the program keeps the chosen appearance and language (#505, #501) in
`subathon-desktop/preferences.ini` under `$XDG_CONFIG_HOME` or `~/.config`, one file for each account of
the computer. On Windows (#2045) it is `data/preferences.ini` in the folder of the program: one program folder
holds the choices of everybody who uses it, and no download may contain `data/`. Qt's disk caches are off
there. Only a choice is saved, never the detected language.
Each save rewrites the whole file through Qt: readable keys stay, also with an unknown value, but comments,
lines that Qt cannot read and all but one value of a repeated key are dropped. Until then a file with such a
line counts as one without a choice. If the file cannot be written, the choice lasts until the program closes,
and a notice at the top of the page says so until a later save of the same choice works.

The list beside the language chooses the format of numbers and dates (#501): "Default", "English (US)" or "German
(Germany)", closed as `1.5` and `1,5`. It applies at once and is kept in the same file as `formatLocale=en_US`, `de_DE` or
empty. "Default", or any other value there, leaves the points of milestones, the time debt, the figures of a change of the
time by hand, the restored event and the exchange rates to the system, a tip in a rule and the durations on the page Time
with a point, and the rest, also the times of the overlay links, to the language. All of these follow the choice, as do the
guided setup with its trial, the maximum below the dial and what is only read on the pages Time and Rules. Held and credited
support with its refunds do not yet. Inputs, typed dates, times of day except those of the overlay links, UTC times, counts
except the usage of the rate provider, percentages and amounts with a base unit stay as they are, and nothing that is saved,
calculated or shown on stream depends on it.

The program draws its text with the built-in Noto Sans Regular and Bold (#2049), embedded under `:/fonts` from
`assets/fonts/noto-sans/`. Emphasised text asks for Bold. If another version of Noto Sans is installed on the computer,
Qt may use that one. Codes and commands keep a fixed-width font of the system, which also supplies the signs that Noto
Sans lacks. If a built-in font does not load, the program opens with the font of the system and writes one line to the log.

The Windows ZIP (#2055, `deploy/windows/`) has the program, Qt, `BUILD.txt` and `licences/`, but not the C++ runtime of
Microsoft: `msvcp140.dll`, `msvcp140_1.dll`, `msvcp140_2.dll`, `vcruntime140.dll` and `vcruntime140_1.dll`. `BUILD.txt` says:

> Is one of these files missing? Install Microsoft’s free Visual C++ x64 package once and try again. For another missing file, extract the whole ZIP into a new folder.
>
> Fehlt eine dieser Dateien? Installieren Sie einmal das kostenlose Visual C++-Paket für x64 von Microsoft und versuchen Sie es erneut. Fehlt eine andere Datei, entpacken Sie die ganze ZIP-Datei in einen neuen Ordner.
>
> https://aka.ms/vc14/vc_redist.x64.exe

DESKTOP-001 (#412) adds a Qt Network client and local sign-in when the server advertises
`api.login.v1`. The address and session stay in memory. Build `subathon_desktop` in the
`sqlite-reference-capture-debug` test tree with `-DSUBATHON_ACCEPTANCE_SUITES=desktop-client`.

DESKTOP-001B (#1187) adds initial-owner setup next to sign-in when the server advertises
`api.owner-setup.v1`. The client never asks whether an owner exists. The setup code and the
password are wiped once the request is sent, and the recovery codes once the owner confirms
them or the connection is lost.

DESKTOP-002 (#414) shows the timer after sign-in when the server advertises
`api.timer-lifecycle.v1`. The client polls once a second and animates the current
phase from the first receipt of each observation. Only a server read can change
the phase, end the timer or update its pause reasons. A connection loss disables
commands and leaves the countdown visible for up to three seconds from the last
valid read. A denied or invalid read clears it immediately. A 401 ends the session
if the request belongs to the present one.

Start, Pause and Resume each trigger a fresh read. Resume clears only the manual
pause. If a command's outcome is uncertain, Retry becomes available only after a
successful read shows the same action still applies. Retry reuses the original
operation ID. Reconnecting never resends a command.

Time by hand (#1600): when the server also advertises `api.timer-adjustment.v1`, a form below the timer's
actions adds or removes a duration, with an optional reason that stays with the record. Before each removal the
person chooses what happens if less time is left: stop at zero, or keep the rest as time debt. Nothing is
preselected or remembered. The page shows only what the server answers, and the dial waits for the next read.
Without a clear answer nothing else can be added or removed until Retry, which sends the same bytes, settles
the change or the sign-in ends. Both inputs are wiped once the change is recorded or unconfirmed, with a new
sign-in, a sign-out and at a normal end of the program; after a refusal they stay. Add time then stands where the answers
were, so after an answer it stays switched off until a double click is over. The model keeps the reason
until the change is settled. Not wiped are the copies named for the token below.

DESKTOP-006 (#422) shows read-only milestone progress after sign-in when the server
advertises `api.milestone-progress.v1`. The panel polls once a second independently
of the timer. It shows exact points, completed targets and any deficit. Before a
positive first target the bar starts at zero. Between targets it uses the server's
interval. A nonpositive first target, an empty track or a completed track has no bar.
A slow or interrupted read leaves the last good sample visible for up to three
seconds from receipt. Denial or an invalid response clears it immediately. A 401
ends the shared session if the request belongs to the present one.
With `api.setup-milestones.v1` the owner can add, change or remove one milestone at a time before the first
Start. Names are visible on stream. Actions remain unavailable. At the left stands every target of the read (#1667), marked as reached,
next or later by the server's count alone; the list goes with the other values.
With `api.milestone-details.v1` (#1794) the same poll reads the names and the times instead, never both
reads. The list, the card and Timer show the name whole and as plain text; one without a name, and every
one of an older server, is "Milestone 3" by its place. The list and the card add when a milestone was
reached, to the minute and in the time zone of this computer. A time that the server does not know is left out.

The window (#1663) is at least 940 x 600. After sign-in a menu at the left leads to Timer,
Milestones, Connections, Held support, Overlay links, Time, Rules, Exchange rates and Server; all but Connections
and Server only if the server offers them. Server has the address, the sign-in, the guided setup and the trial. Until the first
Start a line on Timer leads there. Every session starts on the first page. All pages stay loaded.
While a restored event waits for its owner (#1878), the server offers `api.restore-review.v1` and "Restored
event" is the only entry. It shows the saved clock as the server says it, and reads once after a sign-in and once
for each press on Check server. Only a loss that nobody asked about is followed by one read by itself. Continue
stands behind a question and is never repeated by itself. After it the server offers the usual pages again.
Rules and saved milestones update only while open. Held support reads one page on entry, on Next page or on
Refresh from start. It shows held Twitch support and StreamElements tips. An
automatic credit that was cut off can be resumed after a confirmation, which allows one more attempt.
End attempt ends an acceptance that was cut off, also after a confirmation. That credits nothing, and the
support can be previewed again.
Preview credit opens a card, for a tip with the choices that apply to it. Calculate asks the server what an
acceptance would credit now, or why it cannot be accepted, and stores nothing. Accept then credits the
support using the time that fits at the decision, with a reason of 1 to 256 bytes, and the page shows the
actual credit.
Preview rejection opens the other side of the card and asks at once what holds an acceptance or would not be
credited. Reject is final, credits nothing and needs a reason of its own.
If no clear answer to a decision arrives, the program keeps the request in memory until the session ends.
Only Retry acceptance or Retry rejection sends it again. It is locked while a card is open. Until it has a
clear answer no other support can be accepted, rejected, resumed or ended.
A tip without a value can take the recorded rate or one typed by hand in either direction, with the decimal
sign of the program's language. The estimate then shows the rate, the value and the sources of a recorded rate.
What follows after six decimals, or below 1 after six digits, is cut off and marked.
If the server offers `api.review-previews.v1`, Preview several lets up to five items of the page be selected, each
for acceptance or rejection with its own choices (#1677). Preview selection asks about all of them at once. The
server calculates them in the order of their arrival, each after the acceptances before it, and the page shows the
result on each card, with exact fractions for a rate. Every change removes the results. Confirm ready items then
decides all that are ready and skips the rest, with one reason for the acceptances and one for the rejections. The
decisions are sent one after the other in the same order, and a report says of each what became of it. The first
result that is not as previewed stops the rest, which needs another preview. Only the time added and the time lost
to the cap may differ. A decision without a clear answer stops the rest too, and only Retry sends that one again.
The lock on other decisions then ends only with a clear answer or a new sign-in.
Exchange rates shows what the server says about its rate source: the last successful fetch, its age, waits, failures,
the day of each rate and the limits. It is read on entry, on Check status and once after a lost connection is
back. The age is that of the last successful fetch, as it was at this read. Use Frankfurter/ECB chooses the only
source, and Fetch rates asks for the newest rates within every wait. Each is sent once, and the page then shows
what the server did with it and reads once more. Without a clear answer neither can be sent again. The program
keeps the request in memory until the session ends, and only Retry sends it again, after a good read.
The live progress is read all the time.
The bright line of the ring (#1666) is the share of the maximum that is left, and a text below names the
maximum. Without a present read of the timer and of the guided setup, a first Start or a maximum the line
is whole and the text missing. The grace period has neither, because the main time has run out.
Beside the dial, Timer repeats the next milestone with its name and the state of the two services
(#1665) from the same reads as their pages. Without a current read a card says "Unknown"; it is
missing if the server does not offer the read. The menu shows the dial's time and
state on every page but Timer, and "Time unknown" without a current read. A red mark at Connections
means that a service is disconnected or that Twitch needs its setup. StreamElements is optional
(#1817): without a setup it shows "Not set up" and causes no mark. While the
connection is lost, every page says so at the top.

Time (#1762) shows the six time settings of the first Start and whether they are fixed, when the
server advertises `api.setup-time.v1`. The server alone says that they are fixed. No refused, lost or
older read leaves a setting on the page. The hard end stands in the time zone of this computer.
Until then the owner can edit all six there and save them together (#1763, #1679). The entries
stay beside the server's values until the server confirms them, the owner discards them or the
session ends. The program sends them once and never by itself again. If the settings change
meanwhile, it only lets the owner compare and discard. A hard end is entered as date and time of
day, and the page shows the moment it means before saving: the first of two equal hours, and a
skipped hour moved forward by the gap. One that is not edited goes back exactly as it was read. A
draft keeps the time zone it began with. While the page is offered, the setup on Server no longer
sends the owner to the server file for these settings.

Rules (#1784) shows the rules in force, when the server advertises `api.setup-rules.v1`: the list in
the order of the server and, for the selected rule, its state, priority, group, the rules it excludes,
when it applies (#1785) and what it changes. The list only shows. When a rule applies stands as text: what
every event needs, then the events with "or" between them, each with its own conditions. Conditions in
groups are numbered by their place, "1.2.1". Names, descriptions and texts to compare with are plain
text. The page shows a whole reply or, if this program does not know a kind of event, condition or
change in it, says so and shows none of it. Leaving the page, a refused read and a loss clear it.
Below the list the owner can try all of the rules with a number of Bits (#418): the server says what
they would do with such a cheer, and nothing live changes. Each press sends one trial, which is never
repeated by itself. Its result, or why there is none, goes with the rules it was made with: once the
settings change it is gone, and the page says so. Before the first Start, and with `api.live-rules.v1`
also while the event runs (#1944), the owner can also try the
selected rule switched on or off (#1826): the server says whether it would take this change and what
all of the rules would then do. In the same way the owner can edit the time and points of all
actions of the selected rule, or give a rule without one its first action (#1837). An amount that
nobody edits goes back as the server spelled it, wrong input stays and is never sent, and the server
gives a first action its target. Instead of the amounts the owner can change the list of the actions
once (#1891): add a time or points at its end, give one action the other unit, remove one, also the
last, or move one by one place. A new action or unit begins with a blank amount, the only one that
can be edited then. An action keeps its reference with the other unit, but not its amount or target.
The owner can also change the triggers of a rule once (#1901): add one without a condition at the
end, give one another kind, remove one with its conditions, but never the last, or move one by one
place. The page offers the four kinds that this server receives, and where a condition stands in the
way of one it names the field. A trigger of another kind says that it has no effect yet and can only
be moved or removed.
The owner can add or change one condition using Bits, gifts, pause, display name, person,
subscription tier, subscription type, arrival time or the original amount of a tip. The owner can
check arrival time and display name on each trigger this server receives or for all events together.
Enter the arrival in local time and check the offset beside it. The list shows UTC. Only a payment
trigger offers the tip amount, with an explicit currency. With at least one Twitch trigger the owner
can also compare the person or check whether the event was paused. A second condition beside a single one puts both under
"All". Every other condition is shown and stays as it is. A name and an ID of a condition keep every
character through an edit.
The owner can also remove any one condition (#1912),
even one that cannot be edited here. Only the groups that would be empty without it go with it. All
other groups stay, also one with a single condition. The page shows what goes and what is left
before the trial. Without any condition a trigger takes every event of its kind.
The owner can put a condition or a whole group under All or Not, switch between All and At least one,
remove Not, ungroup without changing the meaning, or move one branch at a time within the same tree.
The page shows the new order and meaning before the trial.
The owner can also insert a rule after the selected one, copy it,
edit its name and description, remove it or move it by one place (#1838). A new rule or a copy starts
switched off, and the result shows the rules in their new order under their new numbers. Texts stay
as they are, except that a no-break space becomes a space and every line end a line feed in a name
or a description of a rule that is edited. The owner can also change the priority of a rule, its
group and the rules that it excludes, all three in one change (#1839). A wrong priority stays and is never sent. A new group gets
its number once it is saved. The page does not judge an exclusion: the trial says why one is wrong,
and names both rules, also if the change breaks one of another rule. The trial saves nothing, and
there is one such change at a time. The
change stays while another rule is read; other settings or a Start end the trial of it until the
owner discards it. A seen Start holds for the whole session. A change that the server has just
accepted in a trial can be saved (#1827). Each press sends one save, which is never repeated by
itself. Only the server's confirmation counts as saved, and only a new read shows what is in force.
Without a clear answer the page says so and keeps the change: tried and saved again it goes out with
the same ID, unless the settings, their revision or the change are others by then.
While the event runs, in the main time or the grace period and also while paused, a change needs a
current read of the timer. Without one, as during a recovery review, and after the end the page says
why nothing can be changed and keeps the entries. The Start ends every trial from before it, also
with the same settings: such a change can only be read and discarded. A saved change applies to
support that the server records from then on. Earlier support keeps its rules, also while it is held.
The trial always begins with the initial time and zero points, never with the running timer.
Milestones, custom events and the limits of the time cannot be changed during the event.

"Sign out" (#1664) at the foot of the menu ends the session on the server too. Only the server's
confirmation, or its answer that the session is over, leads back to the sign-in and wipes the token,
a held link and all data of the session. Otherwise the program stays signed in, says that nothing is
confirmed or sent and never repeats the request. Not wiped are copies in request headers, Qt's
network and TLS buffers, the clipboard and its history, swap and crash files.

The password in place (#1723): the server wants a sign-in younger than five minutes for the
StreamElements token and the Twitch application. From four minutes on, and after a refusal for that
reason, the card asks for the password instead of opening its form. An accepted password makes a new
session and the owner goes on there; what was typed before a refusal is typed again. The program
sends each password once and stays signed in whatever the answer is. It ends the earlier session on
the server about a minute later, once and without a message. If that fails or the program ends
before, that session ends by itself, after 24 hours by default. So does one that nobody knows after
a lost answer; the server does not offer a list of sessions yet. The user name is kept in memory for
this until the session ends. The field is wiped before the call into the model and whenever the
question closes, the model's argument as soon as the request is built, the body after the call and
the answer after reading. Not wiped are the copies named for the token below. A Twitch link that is
under way belongs to the earlier session and has to be started again; the question says so.

DESKTOP links for OBS (#1654): when the server advertises `api.overlay-links.v1`, the owner
makes, replaces and revokes the timer and progress bar links. The program never repeats a
command; after a lost or unusable answer it reads the state and says what that proves. A new
link is held only in memory, covered until Show and again when the page changes, and wiped on
Close, at the end of the session, on a lost connection and when it is no longer current. Not
wiped are Qt's network and TLS buffers, the copies made by Show and Copy (QML, JavaScript, text
field, accessibility), a marked text's selection, the clipboard and its history, swap and crash
files.

The StreamElements token (#1653): when the server advertises `api.streamelements-setup.v1`, the
owner enters or replaces it on Connections. The server first asks StreamElements for the channel of
the token (#1817). The program then sends the token once more, with that channel, to save it. It asks
the owner before that if another channel is in force, or one that the server cannot name. A check and
a save have 60 seconds each and the question 120. Leaving the page, another sign-in or no as the
answer ends the attempt, and only the owner begins another. After a save with a lost or unusable
answer the program reads the state and says what that proves. The field is wiped before the token is sent, whenever the form closes and at a normal end of the
program, not after a crash or a kill. The model overwrites its argument at once, its own copy at
every end of the attempt, and each request body after the call. Until that end it also keeps a
SHA-256 of the token, so that a reply that repeats the token is never used as the handle of a check.
Not wiped are such a reply itself, short-lived copies in QML and `QString`, Qt's copy of the request
until the reply is released, Qt's network and TLS buffers, the clipboard and its history, swap and
crash files.

StreamElements is optional (#1817), and its card and the guide say so. The guide has no console
command for it and nobody has to look for or enter a channel ID. A server that does not offer the
entry gets no card, and the program names no other way. The channel ID that StreamElements named is
shown beside the question and the proof of the save, until the owner leaves the page.

When StreamElements refuses the connection (#1801), the summary on Connections says why and what
to do, also without the form for the token. The program knows only the eight fixed words of
`http-api-provider-status-v1` and shows no text of StreamElements. The one exception is the channel
ID beside `channel_mismatch` (#1813), shown as plain data on a second line. The reason goes with the
facts it came with; after a token is saved, the next read replaces it.

The Twitch application (#1698): when the server advertises `api.twitch-setup.v1`, Connections shows
the return address and the owner enters or replaces client ID and client secret there. The program
never sends them twice by itself, and it names a result only for the revision its own entry got.
Both fields are wiped before the call into the model and
whenever the form closes, and at the end of the program as above. The model overwrites its
arguments as soon as the body is built, the body after the call and the server's raw answer after
reading, since that can hold Twitch's address of an attempt. The state of the link, its
reason and the stored login (#1707) stand on the card only as long as the return address does: they
go with the facts, the connection and the session. Copy beside the return address takes only that
address, and not while an own command runs. Not wiped are the copies named for the token above and
Qt's own JSON storage.

Until the event has started, the pages Timer and Connections say what a Start with a missing link,
or with one that needs a new sign-in, means (#1844). Without current facts they say nothing, and
Start is never locked by it.

Linking the channel (#1702): the same card starts an attempt, opens or copies Twitch's address of
it, and takes the address that the browser shows after the approval. Each command is sent once and
only on a press, and needs no recent sign-in. Another account replaces the linked one only after
the owner agrees to it on the card. Both addresses are private. The model keeps Twitch's address in
one member, outside of its properties, and overwrites it with every read, when the facts are too
old, before every own command, on a loss, at the end of the session, on a change of the server and
at its own end. Nothing opens or copies it by itself, and only a page of `id.twitch.tv` is accepted.
The pasted address is masked and wiped as the two fields above. Not wiped are the copies named
above, the short-lived ones in QML and JavaScript that Copy makes, the one handed to the browser,
the browser with its history, and the clipboard. The server console stays the other way.
