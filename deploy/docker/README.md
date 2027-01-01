# Check a backup with Docker

Read the parent [AGENTS.md](../AGENTS.md) first. This folder builds one local image for Linux x86-64. It only runs
[`check-backup`](../README.md#check-a-backup-with-the-recovery-key), without a network. It is no service, and Podman is not tested.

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

The image starts empty, holds only the files that `stage.py` lists and has no shell. An image for the service may use
another base. **Do not publish the image or give it to anyone.** That first needs all licence texts and sources (#1498).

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
