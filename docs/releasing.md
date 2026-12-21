# Releasing

The rules for versions, tags, releases and history, moved out of [AGENTS.md](../AGENTS.md) on 2026-12-19 to keep that
file short. Paths are from the repo's root.

- **Versions and tags only at a release** (owner, 2026-12-01): changes collect under "Unreleased" in `CHANGELOG.md`. A
  release starts with a Fable review from the last one's commit, its fixes committed and logged in `docs/reviews.md` (owner,
  2026-12-04); then it bumps `VERSION` (`main.c`), tags `v<version>` and makes a GitHub release with `app.bin`, `install.bin`
  and the bridge's `ble_bridge.bin` built from the tag, their SHA-256 in the notes (the pair must match). Build them in a
  `git archive` copy, the bridge with that copy as the current directory and `IDF_PATH` set (`idf.sh` takes the firmware
  folder from the current directory and the SDK from beside the script). Other tags only mark archives (`pre-squash-*`,
  `layout-v1-migration`, `layout-v2-migration`).
  **Version format X.Y.Z from 0.15.0** (owner, 2026-12-03: one scheme across repos, as ECK and GPIB-Adapters): `VERSION`
  is `"X.Y.Z"`, tags `vX.Y.Z`, CHANGELOG headings `## X.Y.Z (date)`, GitHub release titles "FreeHDS vX.Y.Z" (as ECK's
  "ECK vX.Y.Z"). Tags v0.7-v0.14 keep their names, and tools keep accepting X.Y: units in the field report it.
- **History: one commit per release** (owner, 2026-12-04, as ECK): commit work between releases as normal commits; the
  release squashes every commit since the last tag into `FreeHDS vX.Y.Z: <summary>` (body: the squashed subjects),
  tags it (annotated, the same title) and force-pushes `main` and the tag. First `git bundle create
  backups/git-history/pre-squash-<date>.bundle --all` and a `pre-squash-<date>` tag on the old head (a second that day:
  `<date>b`; it keeps the hashes the docs quote reachable); then fix those hashes (`docs/reviews.md`).
