# Web module

React/TypeScript/Vite management/viewer and separate TypeScript overlay. No full scene editor, Node production service, direct DB access or service secrets. Preserve exact numeric JSON strings. Vitest and Playwright have separate responsibilities; OBS checks remain separate. The overlay has its own package in `overlay/` (#451); management and viewer manifests remain a frontend-foundation task, not silently selected here.

Implementation is planned; follow GitHub Issues/Projects (after the final protected MIGRATE-004 cutover merge) and the full specification.
