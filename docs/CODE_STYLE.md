<!-- The sections down to "This repository" are the same in every Home Controls repository (control4-studio,
control4-z2m, home-controls-ui, stick-bridge, zigbee-sniffer, zigbee-studio): change them in all six together. -->

# Code style

How code is written and checked here. CI enforces everything a tool can check; the rest is for review.

## Formatting and lint

The configuration files are the source of truth, and they are the same in every Home Controls repository except for
the list of files each one covers:

| Files | Tool | Config | Check | Fix |
| --- | --- | --- | --- | --- |
| TypeScript, JavaScript, CSS, JSON | [Biome](https://biomejs.dev) | `biome.json` | `npm run lint` | `npm run format` |
| Python | [Ruff](https://docs.astral.sh/ruff/) | `ruff.toml` | `ruff check . && ruff format --check .` | `ruff check --fix . && ruff format .` |
| everything else | your editor | `.editorconfig` | review | |

- 4-space indent (2 for JSON, YAML and Markdown), lines up to 160 characters, LF line endings, a final newline.
- TypeScript and JavaScript: double quotes, semicolons, trailing commas, no spaces inside braces
  (`import {a, b} from "./x";`), arrow functions keep their parentheses (`(x) => x`), `import type` for types, `const`
  unless reassigned. Biome sorts imports: Node built-ins, then packages, then relative imports.
- Biome's recommended rules, with two deliberate exceptions everywhere: hex object keys stay hex (`0x0a: 3`, protocol
  tables read like the wire) and `String.raw` stays where it was written. Tests may export helpers other tests use, and
  may name a property `then` (a test language can have one).
- Python: Ruff's formatter (double quotes), and the rule sets `ruff.toml` lists: pycodestyle, Pyflakes, import order,
  pep8-naming, pyupgrade, bugbear, simplify, comprehensions, Ruff's own, Pylint's errors and async pitfalls. Target
  Python 3.12.
- A suppression names its rule and says why, and is used only where the rule is wrong for that line:
  `// biome-ignore lint/suspicious/noExplicitAny: compiled herdsman`, `# noqa: N802 - aiohttp's handler name`.
  `// biome-ignore format: <why>` keeps a table in rows.
- Generated and copied files are not linted: build output that is committed, and `web/src/kit/` (the Home Controls UI
  kit, copied in by its sync tool and checked by its own `check.mjs`). Change the source, then rebuild or resync.

Run the Python tools at the version CI pins (`.github/ci/requirements.txt`): `uvx ruff@<version> check .`, or install
them into a virtual environment as that file's header says.

## Names

- TypeScript and JavaScript: `camelCase` for functions and variables, `PascalCase` for classes, types and components,
  `UPPER_SNAKE_CASE` for module constants. File names are `kebab-case` (`outlet-dimmer.ts`); a file whose one main
  export is a component or class takes its name instead (`DevicePage.tsx`), and a file with several exports stays
  kebab-case. Biome checks that every name is one or the other.
- Python: `snake_case` for functions, variables and modules, `PascalCase` for classes, `UPPER_SNAKE_CASE` for module
  constants; Ruff checks this. Scripts in `tools/` are `snake_case.py`; Node scripts there are `kebab-case.mjs`.
- Protocol values are written as on the wire: hex for codes and ids (`0xc25c`), names as the protocol spells them
  (with a suppression where that breaks a naming rule).
- npm scripts have the same names everywhere: `lint`, `format`, `typecheck`, `test`, `build`, and `check`, which runs
  them all in CI's order.

## CI

Every repository has the same two workflows, `.github/workflows/ci.yml` (`CI`) and `.github/workflows/release.yml`
(`Release`), written the same way:

- CI runs on every pull request and every push to main; the release workflow calls it before it publishes anything.
- Every action is pinned to a commit with its version in a comment; checkouts don't keep credentials
  (`persist-credentials: false`); the workflow has no permissions and each job asks for only what it needs; a value
  from the event reaches a script through `env:`, never `${{ }}` inside `run:`. zizmor audits all of this.
- Installs use the lockfile and run no install scripts (`npm ci --ignore-scripts`, `pip install --require-hashes`).
- A newer push to a pull request cancels its running check; a push to main or a release's run is never cancelled.
- Jobs run on the organisation's self-hosted runners (label `self-hosted`), except those that need Docker or a
  container (add-on lint, images, firmware). Pull requests from forks and from Dependabot always run on GitHub's hosted
  runners, and so does every release.

The jobs, and the names they report as checks (the names the `main` ruleset requires). A repository has the jobs that
apply to it, in this order:

| Job | Check name | What it checks |
| --- | --- | --- |
| `node` | `Node: lint, types, tests, build` | a Node project at the root: Biome, `tsc`, the tests, the build |
| `web` | `Web page: lint, types, tests, build` | a web page in its own folder (`web/`): the same |
| `python` | `Python: tests` | pytest, with the locked libraries |
| `host-tests` | `C: host tests (ASan + UBSan)` | firmware logic compiled for the host, with sanitizers |
| `firmware` | `Firmware` or `Firmware (<variant>)` | the ESP-IDF build in its pinned container |
| `addon` | `Add-on: lint, base images` | Home Assistant's add-on linter; `base-images.yaml` pins `build.yaml`'s bases by digest |
| `image` | `Image (<arch>)` | the add-on image builds for each architecture and runs |
| `repo` | `Repository: version, lint, workflows, privacy` | the version files agree and the changelog has the version; Ruff; zizmor; the privacy check |

A check name lists only the steps that job has (a page without tests is `Web page: lint, types, build`). When the build
output is committed, the `node` or `web` job ends by checking that the build left the checkout unchanged.

The privacy check (`tools/privacy-check.mjs`) reads its patterns from the `PRIVATE_PATTERNS` secret, or locally from
the file its header names. Pull requests from forks and Dependabot get no secrets, so only there may it skip; it runs
again on the push to main.

Dependabot (`.github/dependabot.yml`) opens weekly, grouped updates for the workflows' actions and Python tools
(`ci: ...`) and for the npm packages (`deps: ...`).

## Commits and pull requests

- One logical change per commit. The subject is one line saying what changed, optionally after an area or a type:
  `SR260: text colour (c4.zr.tc)`, `fix(blueprints): ...`, `ci: ...`, `deps: ...`. The body says why, and what was
  checked.
- A pull request passes CI. A change in behaviour comes with a test that fails without it.
- Nothing personal anywhere: no names of people, rooms or houses, no hostnames, IP addresses or email addresses, in
  code, tests, fixtures, commit messages or PR text.

## This repository

Stick Bridge is ESP32-P4 firmware in C (`main/`, built with ESP-IDF) with a Preact dashboard (`web/`) that the
firmware serves.

- `main/`: the firmware. The C code has no formatter or linter config here; follow the style of the file you are in.
  Logic that can run without ESP-IDF lives in the `*_core.c` files, so the host tests can compile it.
- `web/`: the dashboard, its own npm project (`web/package.json`). Biome's config is the repository root's
  `biome.json`, so its scripts point one folder up: `lint` is `biome ci ..` and `format` is `biome check --write ..`.
  `check` runs `lint`, `typecheck` and `build`; the dashboard has no tests of its own.
- `web/src/kit/` is the Home Controls UI kit, copied in by its sync tool and not linted here; `npm run build` runs its
  `check.mjs` first, which fails if the copy was edited.
- `main/web/index.html` is committed build output: `npm run build` in `web/` bundles the page and
  `tools/inline-web.mjs` inlines it into this one file, which the firmware embeds (so the firmware builds without
  Node). Commit it whenever `web/` changes; CI fails when a fresh build differs from it. Biome doesn't cover `main/`.
  Dependabot's npm updates can't rebuild it, so when it is the only difference, CI keeps the page it built and
  `.github/workflows/dependabot-rebuild.yml` commits it to the pull request and starts CI on it again
  (`workflow_dispatch`, runner `ubuntu-24.04`); that workflow runs no code from the pull request.
- `tools/`: release and test scripts in Python (`release_info.py`, `publish_release.py`, the mock bridge, OTA tests)
  and Node (`privacy-check.mjs`, the inliner). `test/host/`: the host tests, Python drivers (`test_*.py`) that
  compile a C harness (`*_harness.c`) around a `*_core.c` with ASan and UBSan and check its output. Ruff covers both,
  and the other Python scripts under `test/`.

The CI jobs (`.github/workflows/ci.yml`):

| Job | Check name | Why it is here |
| --- | --- | --- |
| `web` | `Web page: lint, types, build` | the dashboard: Biome, `tsc`, the build, and that the committed `main/web/index.html` is that build |
| `host-tests` | `C: host tests (ASan + UBSan)` | the firmware's ESP-free logic (decoders, flashers, log store, radios, unzip) compiled for the host |
| `firmware` | `Firmware` | the ESP-IDF build in the pinned `espressif/idf` container, then the release files (image, MD5, manifest, first-flash image, `dongles.json`, `SHA256SUMS`), kept as the run's `release-files` artifact |
| `repo` | `Repository: version, lint, workflows, privacy` | `version.txt` has a short enough `CHANGELOG.md` entry (`tools/release_info.py`), Ruff, zizmor, the privacy check |

There is no `python` job: the Python here is tooling and test drivers, checked by Ruff in `repo` and run by
`host-tests` and `firmware`. The release workflow (`release.yml`) calls CI on GitHub's hosted runners and publishes the
`release-files` the firmware job built.

Running the checks locally:

```sh
cd web && npm ci && npm run check && cd ..     # Biome, tsc, build (then git status must be clean)
python3 test/host/run_all.py                   # host tests: gcc and zlib's headers; on Windows they run in WSL
python3 tools/release_info.py                  # the version and its changelog entry
uvx ruff@0.17.6 check . && uvx ruff@0.17.6 format --check .
uvx zizmor@1.33.1 --persona regular --min-severity medium .github/workflows
node tools/privacy-check.mjs                   # patterns in ~/.config/stick-bridge/private-patterns.txt
idf.py build                                   # the firmware, with ESP-IDF 5.5.6
```
