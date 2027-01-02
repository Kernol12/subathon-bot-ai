# Run the server and check a backup with Docker

Read the parent [AGENTS.md](../AGENTS.md) first. This folder builds one local image for Linux x86-64. By itself it runs
[`check-backup`](../README.md#check-a-backup-with-the-recovery-key), without a network. The same image can also run
[the service](#run-the-service) with its daily backup. Podman is not tested.

## Build

Use a clean checkout of the same commit on the Ubuntu 24.04 x86-64 computer that built the
[installed release](../native/README.md#builder-handoff). `SOURCE` and `OUTPUT` are two folders that must
not exist yet. After a failure throw both away.

```sh
commit=$(git rev-parse HEAD) &&
python3 -B deploy/docker/stage.py SOURCE OUTPUT &&
docker build --network=none --pull=false --tag "subathon-check:$commit" --file deploy/docker/Dockerfile OUTPUT &&
docker image save --output subathon-check.tar "subathon-check:$commit"
```

The image starts empty, holds only the files that `stage.py` lists and has no shell. **Do not publish the image or give
it to anyone.** That first needs all licence texts and sources (#1498).

## Check

Copy the image file, the backup and `backup-recovery.key` to your own Linux x86-64 computer, never to the server. Run
this as the owner of both, not as root. `COMMIT` is the full commit of the build, the version that made the backup.
**Never share `backup-recovery.key`.** Protect every copy of it, also on its way to this computer.

```sh
chmod 600 backup-recovery.key &&
docker image load --input subathon-check.tar &&
docker run --pull=never --rm --network=none --read-only --cap-drop=ALL --security-opt=no-new-privileges \
  --ulimit core=0:0 --ulimit memlock=262144:262144 --log-driver=none --user "$(id -u):$(id -g)" \
  --tmpfs /tmp:rw,noexec,nosuid,nodev,mode=1777,size=1g \
  --mount type=bind,src="$PWD/backup-20270101T120000Z.sbke",dst=/archive,readonly \
  --mount type=bind,src="$PWD/backup-recovery.key",dst=/recovery,readonly \
  subathon-check:COMMIT /archive --recovery-key /recovery
```

- **Exit status 0:** the key opens the backup, no part is missing and the database inside passed every check.
- **Exit status 2:** the key opens it, but a part is missing. The database inside was not checked.
- **Exit status 1:** nothing is confirmed. The printed line names the reason.
- **Any other status** proves nothing. It can come from Docker, or something ended the check early.
- **Memory:** `/tmp` needs room for the whole database, so raise `size` if it is larger. The check locks up to 256 KiB.
- **Not proven:** that the backup can be restored or that the providers still accept the credentials.

## Run the service

This runs the server alone, for a trial on one computer. It has no network and no published port, so no provider and no
browser reaches it, and sign-in over the network is off. Compose and updates follow in #513, a proxy with HTTPS in #511.

Use one ordinary account with a group of its own for everything below, never root. Nobody else may be able to change the
folders above `SITE`. Every folder in it has mode 0700 and belongs to this account and its group:

| In `SITE` | In the container | Files |
| --- | --- | --- |
| `server/` | `/etc/subathon/server`, read-only | `server.json` 0600, `backup-public.key` 0644 |
| `keys/` | `/etc/subathon/keys`, read-only | `credential.key` 0400 |
| `data/` with `state/`, `state/backups/` and `assets/` | `/var/lib/subathon` | `state/store.sqlite` 0600 |

Make the site **once**, with the installed release and its [library paths](../native/README.md#builder-handoff), your
[server file](../README.md#server-file) and the [public backup key](../README.md#public-backup-key-on-the-server):

```sh
umask 077 && mkdir SITE && cd SITE && mkdir -p server keys data/assets data/state/backups &&
install -m 600 /path/to/server.json server/server.json &&
/opt/subathon/bin/subathon-server set-backup-key --configuration server/server.json SBK1-... &&
(printf SKP1 && head -c 48 /dev/urandom) > keys/credential.key && chmod 400 keys/credential.key &&
touch data/state/store.sqlite
```

**Never make the key or an empty store again for a site that was used.** A missing one needs a backup. Keep the three
folders apart, never one inside another, and `data/` on a local disk. It needs room for 15 backups and twice the
database. Keep `store.sqlite-wal` and `store.sqlite-shm` with the store, and `backup-recovery.key` out of `SITE`.

```sh
docker create --name subathon --pull=never --network=none --read-only --cap-drop=ALL \
  --security-opt=no-new-privileges --ulimit core=0:0 --ulimit memlock=262144:262144 --log-driver=none \
  --user "$(id -u):$(id -g)" --tmpfs /tmp:rw,noexec,nosuid,nodev,mode=1777,size=64m \
  --tmpfs "/run/subathon-server:rw,noexec,nosuid,nodev,size=16m,uid=$(id -u),gid=$(id -g),mode=0700" \
  --mount type=bind,src="$PWD/server",dst=/etc/subathon/server,readonly \
  --mount type=bind,src="$PWD/keys",dst=/etc/subathon/keys,readonly \
  --mount type=bind,src="$PWD/data",dst=/var/lib/subathon \
  --entrypoint /opt/subathon/bin/subathon-server subathon-check:COMMIT container-service example &&
docker start --attach subathon
```

- **`example`** is the installation ID. Keep it and the mounts for every later start.
- **Ready** means that this start printed `listening 127.0.0.1:` with a port and then `server.ready`, no more than that.
- **Stop** with `docker stop -t 30 subathon`. The `docker start --attach` must then end with exit status 0. Start the same
  container again with that command. For another image first remove the stopped one, `docker rm subathon`. The site stays.
- **`container.refused`** and one word, with exit status 1, means that the server did not start and changed nothing:
  `identity` is root or its group, `release` the image, `configuration`, `public`, `credential`, `data`, `store`,
  `assets` and `backups` are the part of `SITE` that is missing, cannot be used as above or has other rights, and
  `runtime` is `/run/subathon-server`. `data` also means that `server/` or `keys/` lies inside `data/`, and `store`
  that the store is empty although `state/backups/` is not. A folder in `data/` whose content cannot be checked
  completely is refused as `data` too.
- **The first backup** follows [five minutes after the start](../README.md#daily-automatic-backup) in
  `data/state/backups`. It does not hold the assets. Check a copy as above.
- **Memory:** the service may lock 256 KiB. Nobody has measured what a large site or provider credentials need.
