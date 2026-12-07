# Deploy module

Docker Compose, Podman Quadlet and native Ubuntu Linux x86-64/Caddy. Preserve state and credential/backup key boundaries. Windows installation-free ZIP, Linux bundled archive/Arch PKGBUILD. No production deployment scripts are supplied as proven. Packaging/restore tests require actual target environments.

The bundled Caddy edge needs Python 3.12 or newer at `/usr/bin/python3`, standard library only; see [caddy/README.md](caddy/README.md). It runs under its own dedicated system user, with no login, used by no other program.

Implementation is planned; follow GitHub Issues/Projects (after the final protected MIGRATE-004 cutover merge) and the full specification.
