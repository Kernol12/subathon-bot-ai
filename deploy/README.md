# Deploy module

Docker Compose, Podman Quadlet and native Ubuntu Linux x86-64/Caddy. Preserve state and credential/backup key boundaries. Windows installation-free ZIP, Linux bundled archive/Arch PKGBUILD. No production deployment scripts are supplied as proven. Packaging/restore tests require actual target environments.

The bundled Caddy edge needs Python 3.12 or newer at `/usr/bin/python3`, standard library only; see [caddy/README.md](caddy/README.md). It runs under its own dedicated system user, with no login, used by no other program.

## Server file

The server reads one owner-edited JSON server file at start; its format is the contract in `server/include/subathon/server/server_file_configuration.hpp`. Use revision 2 (`"revision": 2`) and enter the keys that you need **before the first Start**:

- `providers.streamelements.channel_id`: the StreamElements Account ID, optional. Confirm the channel before Start or keep a working file ID and stored token;
- `providers.twitch.installation_callback_url`: only if Twitch must use another callback URL (`https://...`). Your value is used exactly as written.

With a checked `--deployment` record the server makes the Twitch callback URL itself: your public address and `/twitch`, for example `https://timer.example/twitch`. It does so at every start, never writes it into the file, and also does it for an existing or restored event whose file has none. Connections shows the URL in use if the credential key works. Copy it exactly into your Twitch application. After Twitch sends you there, copy the whole address from the browser into the program, even if the page does not load. After a change of the public address, register the new URL with Twitch.

With a callback URL made by the server, you can link Twitch during the event. If you start without a link, a configured StreamElements channel can run alone. It needs a token to receive tips. With neither service the timer runs alone, and your first Twitch link still takes part. Renew a link that needs a new sign-in. With a URL in the file the event waits for the first Twitch link. Once both services take part, StreamElements continues if Twitch needs a new sign-in. Check Connections for live status. Twitch support can count from the first eligible receipt on the live connection after the join. The server fetches no history. StreamElements reconnects once and shows a gap. A tip sent during that gap can be missed. Stored tips are kept and repeats do not count again.

To give milestones a name, use revision 3 (`"revision": 3`) and add `name` after `target_points`, also **before the first Start**. Every name is optional: `{ "milestone_ref": "m1", "target_points": "100", "name": "Karaoke" }`. A name has 1 to 160 bytes of UTF-8 and is shown as plain text. It may not contain control characters or line breaks, or only spaces. Everything else stays as in revision 2, and files of revision 1 or 2 keep working without names.

Once a subathon has started, the server binds the exact file it was started with. Adding or changing either key, or any other byte of the file, after the first Start leaves the application unavailable with the reason `configuration.changed-after-start`. That reason maps to the operator message id `configuration.changed_after_start` (`localization/messages.json`), which says the same thing.

A timer that the owner saves through the server before the first Start is stored in the database and replaces the whole `timer` value of the file, at once and without a restart. From then on the server ignores other valid values inside that `timer` value, before and after the first Start. Rules that the owner saves before the first Start replace the whole `rules` value in the same way, milestones the whole `milestones` value, and a confirmed StreamElements channel the whole `providers.streamelements` value with the settlement policy then in force. With saved milestones or a saved channel the server treats a file of revision 1 or 2 as revision 3; the file itself stays as it is. An invalid file is still refused, and every byte outside a replaced value still counts as above.

During the event the owner can save rules separately in the database. They apply to new live support stored after the save. Earlier support keeps its rules, even while waiting for review. Keep the file used at Start unchanged.

Two refusals can follow at startup. `configuration.invalid`: the file is invalid, or a saved section does not fit it. The brackets after it name the kind of fault and the key, for example `configuration.invalid (invalid_value at timer.initial_main_ms)`. `no key` means the whole file. For an unknown key only the object that holds it is named, because the name itself could be a secret. `saved timer:` means that the file does not fit the timer in the database, because it names another `timer_ref` or both together are too large. `saved rules:` means that it does not fit the rules there, because a rule names another timer or track than the file or both together are too large. `saved milestones:` means that it does not fit the milestones there, because the file names another `track_ref` or both together are too large. `saved streamelements:` means that the file with the saved channel is too large. `saved sections:` means that the file with more than one of them is too large. No value of the file appears. Repair the file, but see below for more than 64 milestones. `store.refused`: a saved section is damaged or unknown, or the database belongs to another version. The server changes no saved data. The server may create or secure its lock file. The early version check leaves the database and WAL unchanged but may create or change shared memory. Otherwise SQLite may change journal mode and side files. A line directly before it can name the lock file, the path of the database or its version as the reason instead.

A new event can start with at most 64 milestones. With more, up to 4,096, the start is refused with `configuration.invalid (resource_limit at milestones.targets, at most 64 milestones)`. This check follows the opening of the database, so a new database is already initialized. Saved milestones count in place of those of the file. If you have never started this event, reduce the list to 64 or fewer valid targets and restart with the same database and installation ID. If you already started it with this file, do not shorten it. Keep the original file and restore the event's database with its saved settings. Shortening the list would change the file that the event is bound to. An event that an older server started with more than 64 milestones goes on with its unchanged file, but its milestone progress stays unavailable, newly reached milestones are not recorded, and the server may be unable to credit held contributions.

A server program from before the saved rules or the saved milestones does not know that section. It refuses a database that holds it with `store.refused`, so do not go back to such a program.

After a save during the event, use a server that supports live rule changes. A server that cannot read the live rules refuses the database with `store.refused`. A build with only part 1 of #1944 can open it but uses the rules of the Start for new support. Do not go back to either build, even with a backup that contains a live save.

A rule may exclude only a rule of the same file that ranks lower: one with a smaller `priority`, or with the same `priority` and later in the list. This also holds for rules that are off. Otherwise the start is refused, for example with `configuration.invalid (invalid_value at rules.definitions[1].excluded_rule_refs[0], no such rule)` or `configuration.invalid (invalid_value at rules.definitions[1].excluded_rule_refs[0], rules.definitions[0] does not rank lower)`. Counting starts at 0, so this is the first exclusion of the second rule. Only the first mistake is named. A subathon that an older server started with such a file cannot go on with this server, because a corrected file counts as changed. Keep its database and start again with the corrected file and a new one. A backup of such a subathon is refused as well.

## Linux startup example

Copy [server.example.json](server.example.json) to `server.json` and edit it for your event. All values are examples, including EUR, one hour of Main time, two minutes of fresh grace, milestones at 100 and 250.5 points, and a minute added for a tier `1000` subscription or a cheer of at least 100 bits. The sample omits the two optional provider keys above. Without the Account ID you can check a token but cannot save it or receive tips, and without a callback URL in the file and a deployment record Twitch is unavailable. It is a file of revision 2, so its milestones have no names. Keep credentials out of this file.

Keep `milestones.track_ref` as it was at the owner's first sign-in. The rights for the milestones and for points belong to this name. With another name the program does not show the milestones, and rules that add points are not carried out.

The [native systemd layout](native/README.md) uses the host-enabled
`subathon_server` target. Its service passes this argument list directly to the
executable. The credential option names a protected file. Never pass the key itself.

```text
/opt/subathon/bin/subathon-server
  --configuration /etc/subathon/server/server.json
  --database /var/lib/subathon/state/store.sqlite
  --installation example
  --runtime-directory /run/subathon-server
  --credential-key /etc/subathon/keys/credential.key
  --deployment /etc/subathon/server/deployment/record
```

The protected [deployment record](native/README.md#deployment-record) binds the installation
to the HTTPS origin and the edge's private HTTP destination, `127.0.0.1:18080`.
Without `--deployment FILE` the native Host uses ephemeral loopback ports and
disables network sign-in and remote owner setup.

Once a source for the exchange rates is chosen, the server asks `api.frankfurter.dev` for them over HTTPS.

Use the `deployment.release` file that the Host build places beside `subathon-server`.
[deployment.example](native/deployment.example) is **format only**. Install the
[matching runtime libraries and drop-in](native/README.md#builder-handoff)
and fill the three site fields while stopped. **Keep public access closed**
until you complete the [record, isolation and readiness checks](native/README.md#deployment-record).

Reuse the same installation ID and database on restart. Use the matching server for an older or newer database. Startup never upgrades it. An empty database is initialized without creating an owner or starting a timer. If initialization was interrupted after migration and the identity is missing, startup refuses with `installation.missing`. It never recreates the identity on restart.

### Initial owner setup with the native Host

While the server is running, use the same system account and replace `DIR` with
the runtime directory passed to that server. Before issuing a setup code or
an overlay link, set the [library and plugin paths](native/README.md#builder-handoff).

```sh
/opt/subathon/bin/subathon-server issue-setup-code --runtime-directory DIR
```

The command reads no password. On success it prints the single-use setup code and its UTC expiry to standard output and exits with status 0. The code expires after 15 minutes. Issuing another code invalidates the previous one. A refusal prints `owner exists`, `busy` or `unavailable`. The command exits with a nonzero status if it cannot issue a code.

### OBS overlay links

With a verified HTTPS deployment, run either command as the server user with the same runtime directory. You can issue links before setting up the owner.

```sh
/opt/subathon/bin/subathon-server issue-overlay-link timer --runtime-directory DIR
/opt/subathon/bin/subathon-server issue-overlay-link progress --runtime-directory DIR
```

Keep the entire link secret. Copy the one line printed on success into the corresponding OBS browser source. Issuing a new link replaces the old link for that overlay immediately. The other overlay keeps its link. If delivery fails, the replacement may already have committed. Issue another link explicitly if you need one.

Set both browser sources in OBS to a width of 1920 and a height of 1080.

The owner can also make, replace and revoke the links over the management API. After a revoke this command makes a new link.

### Backup recovery key

This command creates the file that opens your [encrypted backups](#make-a-backup-by-hand).
Run it on a Linux computer you trust. It needs no server and no network,
only the program with its [libraries](native/README.md#builder-handoff). Do not run it as root.

Use a new folder of your own. Neither the group nor others may write to it, and nobody else may
be able to replace its parent folders.

```sh
mkdir -m 700 backup-key && cd backup-key &&
/opt/subathon/bin/subathon-server make-backup-key
```

On success the command saves `backup-recovery.key` and prints a public text that starts with
`SBK1-`. You may send that text openly. Never send the file to anyone. Only a
[restore](#restore-a-backup) needs a copy on the server for a short time.

- **The file has no passphrase.** Whoever has it can open your backups. Only your account can read
  it (mode 0600). Keep that protection on every copy.
- **Keep copies offline.** Without the file nobody can open the backups that belong to it. Account
  recovery codes do not help. If you make a new key later, keep the old file for the older backups.
- **An existing `backup-recovery.key` is never replaced.** Use another folder for another key.
- **`A temporary key file may remain`**, or a crash, can leave a file whose name starts with
  `.backup-key-`. It can hold a private key. The command never removes one from an earlier run.
  Delete it yourself.
- **`Could not confirm the save`** means that the file is there but might not survive a power
  failure. Check that it has 69 bytes and copy it, or make a new key in another folder.
- **`Could not show its public key`** means that the file is good. Ignore any part of the public
  text. A later version will read the text from the file. Until then make a new key in another folder.

### Public backup key on the server

Give the server the public text from `make-backup-key`. Every later backup is made for the saved
key. The server may be running or stopped.

```sh
sudo /opt/subathon/bin/subathon-server set-backup-key \
  --configuration /etc/subathon/server/server.json SBK1-...
```

Run it as the owner of the configuration file and its folder: root in the native package, your own
account on a private computer. Neither the group nor others may write to them, and nobody else may
be able to replace their parent folders. Use the same configuration path as in the start command of
the server. The key is saved beside that path. Its file is `backup-public.key`. The command does not
change the configuration file.

- **Compare the whole public text** with the one that `make-backup-key` printed. The check digits
  find copying errors. They cannot show whose key it is.
- **Never leave `backup-recovery.key` on the server.** Keep every private file offline.
- **To replace the key,** run the command with the new text. It changes nothing and shows the saved
  text. Repeat it with `--replace` and that saved text at the end. Older backups still need their
  older private key, so keep the older file.
- **A damaged or unsafe `backup-public.key`** is never replaced. Inspect it, remove it by hand and
  set the key again.
- **`Could not confirm the save`** means that the old file may already be replaced. Inspect
  `backup-public.key`.

### Make a backup by hand

Run this as the user of the service with the paths of the start command. The server may be running
or stopped. Set the [library and plugin paths](native/README.md#builder-handoff) first.

```sh
/opt/subathon/bin/subathon-server make-backup --configuration /etc/subathon/server/server.json \
  --database /var/lib/subathon/state/store.sqlite --credential-key /etc/subathon/keys/credential.key
```

The command saves one encrypted file in the folder `backups` beside the database and prints its
name. The file holds the database and, if you name it, the credential key. Before the first Start it
also holds the configuration file. After Start the database itself holds the configuration. Keep
about twice the size of the database free. A plain copy of the database is not encrypted and lacks
the other parts.

- **To use a backup,** [restore it](#restore-a-backup) into a new folder.
- **Copy every backup to another computer.** Nothing deletes a backup that this command makes.
- **Exit status 2 and `-incomplete` in the name** mean that a part is missing. The command prints
  which one. Saved credentials may not open because they are damaged, the named credential key does
  not fit, or you named none. Before the first Start the configuration file may also be missing or not
  valid. Leave out `--credential-key` only if that key is lost.
- **Check that the saved public key is yours** before you rely on a backup. After a change of the
  key, older backups still need their older `backup-recovery.key`. `backups/key-history` lists the
  changes. Do not edit it.
- **`backups/key-history is damaged or not safe`** means that no backup is possible until you act.
  Keep a copy of the file elsewhere, remove it from `backups` by hand and run the command again. A
  new history starts. Nothing you need is lost, because every backup names its public key itself.
- **A backup does not prove who made it.** Anyone who knows the public key can make one.

### Make a backup with a request ID

Add `--kind manual|automatic|pre-upgrade --request ID` at the end of that command. ID is a new
random number of 32 lowercase hex digits, for example from `openssl rand -hex 16`. The ID becomes
part of the file name, and `backups/requests/<ID>` records the request and its result. Do not edit
these records.

- **The same request again** makes no second backup. It checks the saved file and gives the first
  answer again. If the file is missing or was changed, the request is refused. The same ID with
  another request is refused too.
- **A failed or uncertain request that was recorded needs a new ID for a new try.** It can give
  its answer again only if the database can be found and read and, for a finished backup, if that
  file can be checked. A refusal before the record exists, such as `Stop the server first.`, leaves
  the ID usable.
  `Backup result uncertain.` means that the command was stopped or could not write its result. A
  finished file may exist, but nothing confirms it and nothing removes it.
- **`automatic`** keeps the newest 14 complete automatic backups of this database, or as many as
  `--keep K` says, from 1 to 365. It removes older ones only after the new one is safely saved, and
  only files that are still exactly as recorded. A smaller number removes nothing until a new
  complete automatic backup is saved with it. Every other backup stays until you delete it.
- **`pre-upgrade`** needs a stopped server (`Stop the server first.`). A complete one also records
  the fingerprint of the stopped store: the SHA-256 of the database and that of its WAL file, or a
  dash if the WAL file is missing or empty. The server and this command use the file
  `<database>.lock` for that. Do not remove it. If other users got rights to it and yours can
  still read and write it, both set them back to 0600. If it has a second link, both refuse it and
  say so until you remove that link. A second hard link of the database has a lock file of its own,
  so never use one. A server program from before this change does not take this lock, so stop such a
  server yourself.
- **Another disk for the backups** can only be mounted at the folder `backups` itself. Let the empty
  folder below the mount belong to root, so that the command refuses when the disk is missing. This
  was not tried on a real mount.

### Restore a backup

This has not been rehearsed on a real installation yet. Practise it with a copy first. The command
makes a new folder and changes nothing else. Everything after the backup is missing in it.

1. Stop the server, its workers and everything that restarts them. Keep the old installation, its
   keys, `backup-public.key`, backups and records as they are.
2. Use a Linux computer that you trust and the account of the service, not root. Restore only your
   own complete backup. Nothing in the file proves who made it.
3. Choose an existing folder of that account on one protected disk, by its full path. No folder up
   to `/` may be a link or let the group or others write, and each belongs to root or that account.
   In a container mount this folder, not the new one in it.
4. Copy the recovery file to that computer only for the restore, private (0600) and best in memory.
   Keep the original offline. Both files may have relative paths, as in `check-backup`.
5. Run the command. Ctrl+C can leave an unfinished folder with readable data and the credential key.
   ```sh
   /opt/subathon/bin/subathon-server restore ARCHIVE --recovery-key FILE --into FOLDER
   ```
6. Remove the copy of the recovery file at once, also after a failure.
7. Only after exit status 0 select the printed folder below yours: its `store.sqlite`, its unchanged
   `server.json`, your checked deployment record, and the exact installation ID from that record or
   the old start command. The printed ID is only for comparison, because a `?` in it can stand for an
   invisible character. If the exact ID is lost, use the printed one only if it has no `?`. Use its
   `credential.key` if it has one. Otherwise leave out `--credential-key`, except on a
   [native site](native/README.md#restore-a-backup), which keeps its own key and the option.
   **If the exact ID is lost and the printed one has a `?`,** install `sqlite3` and Python 3 and run
   this inside the new folder while the server is stopped. It changes nothing and creates no file.
   Then `$HEX` is the ID for the deployment record. In the start command write `"$ID"` with the
   quotes, in the same shell. Only line breaks at the very end of an ID are lost.
   **Stop if a command reports an error or `echo "$HEX"` shows an empty line.**
   ```sh
   HEX=$(sqlite3 -readonly 'file:store.sqlite?immutable=1' 'SELECT lower(hex(installation_ref)) FROM subathon_account_installation')
   ID=$(python3 -c 'import sys; sys.stdout.buffer.write(bytes.fromhex(sys.argv[1]))' "$HEX")
   ```
8. If `backup-public.key` is missing beside that `server.json`, also on another computer, [set the
   verified public text](#public-backup-key-on-the-server) there as the account of the service. Use
   new request IDs for backups.
9. Start the server and review the [restored copy](#restored-copies).

**Exit status 1** also covers an incomplete backup. This release refuses a backup of an older
version without changing it. After a failure or an interruption wait for the end of the command.
Keep `restore-unfinished-…` and `restored-…` private, check their owner and contents, and remove
only what you know. Never rename, reuse or select a doubtful copy. Start again from the backup.

### Restored copies

A complete restored copy waits for the owner. With a checked deployment the server says
`server.restricted` and accepts only negotiation, sign-in, sign-out, review and Continue. Without it
the copy stays closed. Keep your original installation.

Use the owner login from the backup. Accounts, roles and passwords are those of the backup, a link
that you replaced since may work again, and everyone signs in again. Check the saved time, pauses
and fixed end. Providers were offline, and old messages stay held. After continuing add missed
support and, if you may, correct the time by hand. Continue restarts the server and disconnects
clients. If the reply is lost, reconnect and check before acting. An operator stop keeps the server
stopped.

The names `restore-unfinished-…` and `restored-` with 64 characters from `0-9a-f` are reserved for
the folder of a restored database. Do not use them for your own folders and do not rename or move a
restored folder. On refusal the server prints one of these lines and then `store.refused`:

- **`Restored copy unfinished.`** The restore was not completed. Use the folder for nothing else.
- **`Restored copy in wrong folder.`** The restored database of this folder is missing or damaged,
  belongs to another version or installation, or was moved. Check that the right disk is mounted.
  The server never creates a database in such a folder.
- **`Restored copy requires Recovery review.`** The restored database is complete and waits.

A server program from before these lines does not know the names. It refuses a complete restored
database only because of its newer version. Never start it on such a folder.

### Daily automatic backup

The running server makes a backup by itself every 24 hours and keeps the newest 14 complete ones.
The owner can change both numbers over the management connection, also after the event has started:
1 to 8760 hours and 1 to 365 backups. No program of this project shows them yet. The next hourly
check uses new numbers without a restart, and a backup that already runs keeps its old ones. The
server saves them in its database, not in the server file. The folder `backups` beside the database
is fixed. The daily backup needs the [public backup key](#public-backup-key-on-the-server).
If you set that key later, the first backup follows within an hour, without a restart.

The owner can also ask for a backup at once over the management connection. It stays until you
delete it, and the next automatic check follows five minutes after its end. If it fails, the log of
the server names the reason.

Five minutes after the start and then every hour the server runs its own `make-backup` with a new
ID and `--kind automatic --keep 14 --every 24`, or with your numbers. `--every HOURS`, from 1 to
8760, saves only when the newest automatic backup is that old (five minutes less are enough),
whatever number it was made with. The records hold this time. So a restart does not move it, and
several missed days give one backup. The log of the server shows the
result of the first run, of every backup and of every failure. The three facts in UTC come from the
command, so after a failed start or an early crash there may be only the line of the server:

```text
backup.last_complete=20270101T120000Z
backup.last_failure=none
backup.next_due=20270102T120000Z
```

- **`last_failure`** names the newest backup that is `failed`, `incomplete` or `pending`, which means
  stopped before its result. It stays after a later success. An error before a backup begins, such as
  a missing public key, has only its own line. `unknown` means that the records could not be read.
- **After a failure** the server tries again an hour later. An incomplete backup counts as made.
- **The server ends a backup** that takes an hour, and a running one when it stops itself.
- **These lines do not say that a file is still there or can be read.** Check a copy as below.
- **After a new installation under the same paths** the first automatic backup can come up to 24
  hours later. Make one by hand.
- **Keep room** for one more backup than you keep, 15 by default, and twice the size of the
  database.

### Check a backup with the recovery key

Do this on your own computer, never on the server. It needs Linux on x86-64, the program and its
matching [libraries](native/README.md#builder-handoff), but no installed service and no network.
There is no such command for Windows. Copy the backup and `backup-recovery.key` to that computer.

```sh
chmod 600 backup-recovery.key
/opt/subathon/bin/subathon-server check-backup backup-20270101T120000Z.sbke \
  --recovery-key backup-recovery.key
```

The command only reads both files and never changes them. Neither file may be changed during the
check, and the check cannot rule out every change made at the same moment.

- **Exit status 0** means that the key opens the backup, that the backup reports no missing parts,
  and that the database inside, its saved settings and the clock passed every check. The key in the
  backup also opens every saved credential. The additional line
  `Restored copy requires Recovery review.` means that the backup was made from a
  [restored copy](#restored-copies) that still waits.
- **Exit status 2** means that the key opens it, but it reports a missing configuration file, saved
  credentials that did not open when the backup was made, or both. The database inside was then not
  checked.
- **Not checked** is whether the providers still accept the credentials. No result proves that the
  backup can be [restored](#restore-a-backup).
- **Exit status 1** means that nothing is confirmed. The backup may be damaged, cut off or made for
  another key. After a change of the key, older backups need their older `backup-recovery.key`.
- **`Check the recovery key file`** means that it is no recovery key, or that it does not belong to
  you alone. A USB stick may not support Linux rights. Then make a private copy on the computer
  first, and delete it after the check.
- **`This program cannot check this database version`** means that the backup comes from an older or
  newer version. Use the program version that made it.
- **The database needs free space for a short time.** The command puts a readable copy into a new
  private folder `subathon-check-…` in `/tmp`, or in the folder that `TMPDIR` names. If `/tmp` lies
  in memory and is too small, use `TMPDIR=/var/tmp`. Other accounts may not be able to change the
  folder's path, which must be absolute and without links.
- **The copy is gone before the database is checked,** also after Ctrl+C. If the command says
  `A temporary database may remain`, or if it was killed hard while it made the copy, look for a
  `subathon-check-…` folder there. Wait until no check is running. Check the owner and contents
  first. The folder may contain readable server data or only someone else’s file. Remove only your
  own known temporary copy and its empty folder. Keep anything you do not recognise.
- **`Could not use the encryption library or protected memory`** usually means that your account may
  lock too little memory. 256 KiB are enough (`ulimit -l`).
- **Keep the recovery key offline.** Only a restore needs a copy on the server. No command stores it.
- **A good result does not prove who made the backup.** Take it from your own server.

### Build without the native Host

This build can write to the database, including a Freeze checkpoint on restart. It has no HTTP host or signal handling yet (#1467). After successful local startup it reports `host.unavailable`, drains and closes the writer, and exits with a nonzero status.
