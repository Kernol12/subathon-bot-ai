# Twitch Subathon Bot

A self-hosted subathon bot in C++20 and Qt 6, developed by AI agents under the
owner's rules. It is under development and is **not yet a working subathon bot**.
The product is defined by the [specification](docs/specification.md).

Specification version: 0.45

[![License: GPL-3.0-or-later](https://badgen.net/static/license/GPL-3.0-or-later/blue)](LICENSE.md)
[![CI](https://github.com/Kernol12/subathon-bot-ai/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/Kernol12/subathon-bot-ai/actions/workflows/ci.yml)

## Status

- Planning and task status live in
  [GitHub Issues and the project board](https://github.com/users/Kernol12/projects/1).
  Pull requests hold the reviews.
- The current goal and the running state are in the
  [checkpoint](progress/coordinator-checkpoint.md).
- CI covers bounded components and simulations. It does not establish a production
  host, live providers, UI, platform, deployment, security, performance or release
  readiness. No live credentials are needed, and the default build contacts no
  service.

## Where to read

| Reader | Start with |
| --- | --- |
| Any agent | [AGENTS.md](AGENTS.md), then [the workflow](docs/AGENT_WORKFLOW.md) |
| Coordinator | [Coordinator page](docs/COORDINATOR_PROMPT.md) and the [checkpoint](progress/coordinator-checkpoint.md) |
| Advisor | [Advisor page](docs/ADVISOR.md) |
| Design | [Architecture](docs/ARCHITECTURE.md), [decisions](docs/decisions/README.md) and [test strategy](docs/TEST_STRATEGY.md) |
| Setup | [CLion setup](docs/CLION_SETUP.md), [CI](docs/CI.md) and [schema validation](docs/schema-validation.md) |

## Build

The scaffold preset needs CMake >=3.25, Ninja, a C++20 compiler and Python >=3.10.
Product code needs Qt >=6.12; the other presets and their libraries are described in
[CLion setup](docs/CLION_SETUP.md).

```sh
cmake --preset scaffold-debug
cmake --build --preset scaffold-debug
ctest --preset scaffold-debug
python3 tools/check_project.py
```

## Repository map

- `core/`, `server/`, `desktop/`, `web/`, `integrations/`: product code, each with its
  own `AGENTS.md`.
- `schemas/`, `localization/`, `deploy/`, `dependencies/`: formats, translations,
  deployment and pinned libraries.
- `tests/`: acceptance, regression and tooling tests.
- `docs/`: specification, architecture, contracts, decisions and agent rules.
- `tools/`: Python repository and build tools.
- `.github/workflows/ci.yml`: the required checks.

Archived receipts and their index are available at the tag
[`evidence-archive-2026-11`](https://github.com/Kernol12/subathon-bot-ai/tree/evidence-archive-2026-11/docs/evidence).
The license is GPL-3.0-or-later; see `LICENSE.md` and `COPYING`.
