# Branches and Releases

How code moves from a change to a published build. The workflows are in
`.github/workflows/`; this document is the reasoning behind them.

> **Status.** The workflows and both branches exist, and Linux builds and passes its tests.
> The first tag, Windows code signing, a desktop-tested Linux package and the nightly/beta channels do not yet — see
> [Open items](#open-items).

## Branches

| Branch | Holds | Receives changes by | Builds |
| --- | --- | --- | --- |
| `devel` | Integration; the default branch; every PR targets it | Pull request or direct push | macOS DMG (signed and notarized), Windows ZIP (unsigned), docs at `/nightly/` |
| `main` | Released states only | Fast-forward from `devel` at release time | Docs at the site root |
| `gh-pages` | The published documentation | `docs.yml` only | — |

`main` never gets a commit of its own, so nothing has to be merged back into `devel`.
The original MeshLab needed an automatic `main → devel` merge because its release
workflow committed the version from CI; here the version is an ordinary commit on
`devel`, made by the maintainer.

## Versions and tags

The version is `MESHLAB2_VERSION` in `CMakeLists.txt` (`YYYY.MM`). A release is a tag on
`main` with exactly that string — `2026.11`, without a `MeshLab-` prefix. A hotfix adds a
third field (`2026.11.1`); the Windows version resource pads to four numbers
(`2026,11,1,0`).

`release.yml` runs on such a tag and refuses to continue unless the tag equals
`MESHLAB2_VERSION` and the tagged commit is an ancestor of `origin/main`.

The title bar and the About box name the build as the original MeshLab did: a release by
its version (`MeshLab 2026.11`), any other build -- a nightly, a local one -- by the day it
was configured (`MeshLab 2026.10.29`, UTC, like the artifact names). The packaging
workflows pass `-DMESHLAB2_RELEASE_BUILD=ON` only when `release.yml` calls them with a
version; the date is otherwise refreshed at every configure, which a commit triggers.

## Releasing

A release is started by **pushing a tag**, not by running a workflow by hand. The tag
name is the version, and `release.yml` takes it from there.

1. On `devel`: bump `MESHLAB2_VERSION` in `CMakeLists.txt`; make sure `vcglib/` is
   clean, pushed to `origin/devel` and its gitlink bumped (see `AGENTS.md`); make sure the
   tests pass.
2. Fast-forward `main` to that commit and push it. This deploys the release docs.

   ```bash
   git switch main && git merge --ff-only devel && git push origin main
   ```

3. Tag that commit with the version and push the tag. This starts `release.yml`.

   ```bash
   git tag 2026.11 main && git push origin 2026.11
   ```

4. `release.yml` checks the tag, builds the signed macOS DMG, the Windows ZIP, the Linux
   AppImage and the `pymeshlab2` wheels, and creates a **draft** GitHub Release with all
   of them attached and generated notes. Watch it in the Actions tab.
5. Open the draft, download and try the artifacts, then publish it by hand.

The workflow stops before building if the tag does not equal `MESHLAB2_VERSION` or the
tagged commit is not on `main`, so a mistyped tag cannot produce a release.

### If a release run fails

Nothing is public until the draft is published. Delete the draft release on GitHub if
one was created, delete the tag, fix the cause, and tag again:

```bash
git tag -d 2026.11 && git push origin :refs/tags/2026.11
```

Artifacts built for a release are named `MeshLab-<version>-<platform>`; those built on a
push are named `MeshLab-<date>-<commit>-<platform>` and expire after 14 days. Actions
artifacts are visible only to logged-in GitHub users, which is why a release attaches
its files to the GitHub Release instead.

## Python wheels

`wheels.yml` builds `pymeshlab2` with cibuildwheel for CPython 3.10–3.14 on macOS
arm64 and Windows x64, and runs `python/tests` against every wheel. Its settings are
in `pyproject.toml` (`[tool.cibuildwheel]`), so a local `cibuildwheel` run builds the
same thing. The wheel's version is `MESHLAB2_VERSION`, read by scikit-build-core, so a
tagged release and its wheels always agree.

It runs on a release tag (called by `release.yml`), by hand, and on `devel` pushes that
touch the bindings or the packaging (`src/python`, `python/`, `pyproject.toml`,
`vcpkg.json`, the macOS repair script). Plugin changes do not trigger it: the
application workflows already build every plugin on every push.

The wheels are attached to the draft release; they do not reach PyPI on their own.
Publishing is a separate, deliberate step, not yet automated — see Open items.

## Hotfixes

Branch from the release tag, fix, merge into `main` and into `devel`, bump to
`YYYY.MM.N`, tag. The release workflow is the same.

## How installs learn about a release

A running MeshLab asks once a day whether a newer version has been published, and says so
in the status bar. It never downloads and never installs: the release page opens in the
browser and the user decides. `Help > Check for Updates` asks on demand, in every build.

The automatic check runs only in a release build (`MESHLAB2_RELEASE_BUILD`). Every other
build is named by the day it was configured, which is not a version, so comparing it with
a release is meaningless — and nobody building from source wants the notice.

### Two endpoints

| | Address | Counts | Falls over when |
| --- | --- | --- | --- |
| Primary | `https://update.meshlab.net/v1/latest.json?v=&os=&arch=` | yes | we are down |
| Fallback | `.../releases/latest/download/update.json` | no | GitHub is down |

The primary is a small handler on a host we own, and its counters are MeshLab's install
census — see [usage_statistics.md](proposals/usage_statistics.md), tier 0. The hostname is
the only part a shipped binary cannot be talked out of, so it is ours rather than a
vendor's: whatever serves it can be replaced with a DNS change.

The fallback is written by `release.yml` and attached to the release, so there is no
manifest to keep in step with anything — `latest` resolves itself. It is deliberately
**not** `api.github.com`, which is capped at 60 requests an hour per IP shared with every
other unauthenticated caller behind that address; a university NAT can exhaust that. A
release asset carries no such cap. It only becomes reachable once the draft release is
published by hand, which is the behaviour we want.

Both answer with the same two fields — the fallback *is* a GitHub release object — so one
parser serves both.

### What the request carries, and what it must never carry

`v`, `os` and `arch`: the running version, one of three operating-system families, and
one of three architectures. No identifier, no cookie, no document, nothing about what the
user does in MeshLab, and a constant `User-Agent`. The platform is decided at compile
time rather than read from `QSysInfo::productType()`, which on Linux names the
distribution and would be a fingerprinting bit nobody asked a question about.

**This payload is frozen at what the check functionally needs.** Anything else belongs in
the opt-in channel, because a field added here is not a schema change, it is a change of
legal basis. The daily cap is what makes the counts mean *installs in use* rather than
*launches*, so it is load-bearing, not politeness.

`update.checkAutomatically` (Preferences > Update) turns the automatic check off, as does
the `MESHLAB2_NO_UPDATE_CHECK` environment variable. `--script` and `--generate-docs`
return before the main window exists, so neither ever checks.

### Serving the primary

`server/update/` — a Cloudflare Worker, about 90 lines of service and a `wrangler.toml`.
It counts the request and answers with the newest release, derived from GitHub's own
`releases/latest` cached for five minutes, so publishing a draft by hand still propagates
on its own and GitHub stays the single source of truth. Roughly 25 000 counter rows a
year at any scale, because it is versions x platforms x days and not users.

Deploying it, once:

1. A Cloudflare account — a project one, not a personal one: this outlives all of us.
2. Move `meshlab.net`'s nameservers to Cloudflare. **Disable DNSSEC at the registrar
   (Tophost) first**, which is the one mistake that takes a domain hard offline rather
   than degrading; check `dig +short DS meshlab.net` is empty. Compare Cloudflare's
   imported records against Tophost's panel before flipping — its scan is not guaranteed
   to find everything, and `dig` only finds names you already know. Set every existing
   record to DNS-only (grey cloud): Cloudflare is then purely a DNS server and GitHub
   Pages traffic flows exactly as it does today. Both nameserver sets answer during the
   48-hour transition, so identical zones make the move unobservable.
3. `npx wrangler deploy` from `server/update/`, which also claims
   `update.meshlab.net` as a Custom Domain.
4. Confirm Workers Logs is off (the Worker > Observability). New Workers get it on by
   default and it retains request metadata including the client address, which is what
   this endpoint promises not to keep. `wrangler.toml` asks for it off, but that spelling
   is documented for containers rather than Workers, so check rather than assume.

Reading the counters — the SQL API, at
`api.cloudflare.com/client/v4/accounts/<account>/analytics_engine/sql`:

```sql
SELECT blob1 AS version, blob2 AS os, blob3 AS arch, SUM(_sample_interval) AS installs
FROM meshlab_census WHERE timestamp >= NOW() - INTERVAL '1' DAY
GROUP BY version, os, arch ORDER BY installs DESC
```

**`SUM(_sample_interval)`, never `COUNT()`.** Analytics Engine samples adaptively under
load and each row carries the interval it stands for; counting rows silently undercounts
exactly when traffic matters most. Country is a separate dataset (`meshlab_country`) with
no key joining it to the census, deliberately, and is written for a tenth of requests, so
multiply that one by 10.

Free tier: 100 000 requests a day and 100 000 data points. Past the request ceiling the
Worker returns error 1027, the client falls back to GitHub, and the feature keeps working
— only that day's tail of counts is lost. So the free tier is safe to run into; the $5
Workers plan is the answer when it happens regularly.

Two things the endpoint must never do. It must not sit behind a CDN or a cache rule,
which would absorb the requests the count depends on; it serves `Cache-Control:
no-store`. And it must not hand out a per-client `ETag`, which would be a supercookie —
any `ETag` has to be content-derived and identical for every caller.

### What is not covered by the tests

`tests/test_updatecheck.cpp` pins the version comparison and the manifest parsing,
including that an answer naming a page outside this repository is refused before it can
reach the user's browser. The request itself is not reachable from ctest — it needs the
network, an endpoint and a working TLS backend. Qt's TLS backend is a **plugin**: if
`libqopensslbackend` and OpenSSL are missing from the Linux AppImage, every HTTPS request
fails with "TLS initialization failed" and the feature is silently dead on that platform
alone. Check it on all three packages before trusting a release.

## Signing

| Platform | Where it happens | Credentials |
| --- | --- | --- |
| macOS | Every `devel` push and every release (a nightly has to run on other machines) | Repository secrets `MACOS_CERTIFICATE_*`, `APPLE_API_*` |
| Windows | Releases only, once set up | Certum Open Source Code Signing; not yet automated |

The Windows workflow assembles the portable folder, then zips it; the signing step goes
between the two, because a ZIP cannot carry a signature.

On macOS, `macdeployqt` signs the bundle and [dmgbuild](https://github.com/dmgbuild/dmgbuild)
(2.0.0, MIT, installed with pip) lays out the disk image: the `Applications` link, the
background in the classic viewer gradient and the volume icon, set in
`resources/macos/dmg_settings.py`. It writes Finder's layout file itself rather than
scripting Finder, so it behaves the same on a CI runner. `scripts/package-macos-dmg.sh`
needs it on `PATH`, or named by `DMGBUILD`.

## Build caches follow the default branch

GitHub lets a run restore caches saved by its own branch and by the **default** branch,
not by other branches. The vcpkg dependencies take hours to build, and the builds that
save them run on `devel`; a release run on a tag can reuse them only if `devel` is the
default branch. Otherwise every release starts from a cold cache.

### Helper programs

QuadWild and TextureConsolidation run as separate executables built from submodules,
and building them took about half of a cold Linux build (QuadWild 7 min, the
TextureConsolidation helpers 6 min, with all four cores) and 12 minutes of QuadWild
alone on Windows, although their sources change only when the submodule is bumped.
`.github/actions/helper-cache` keeps the five programs (25 MB) between runs, one cache
entry per set, keyed on the runner image, the submodule commit, the plugin's
`CMakeLists.txt` and `MACOSX_DEPLOYMENT_TARGET` (set only by the wheel jobs, and
checked by delocate). It sets `MESHLAB2_HELPERS_CACHE_DIR` in the environment, which
the root `CMakeLists.txt` reads: a plugin that finds its helpers there uses them and
skips the external build; otherwise it builds them and copies them in, and the save
step stores each set that is complete and was not restored.

Measured on 2026-11-03 before choosing this over ccache: the cache budget was 9.0 of
10 GB, and a compiler cache of a few GB per platform would evict the vcpkg caches,
whose cold rebuild costs two hours on Windows. Restoring the helpers' build directories
instead would not work: a fresh checkout makes the sources newer than the restored
objects, so the inner build recompiles everything.

## Open items

- Make `devel` the default branch on GitHub (Settings → Branches). Do this before the
  first release, for the cache reason above; branch protection comes after.
- Windows signing step (waiting on Certum activation and a manual `signtool` test).
- Linux: `linux-appimage.yml` builds, tests and packages an AppImage on `devel` pushes,
  and `release.yml` attaches it to a release. It packages and passes a headless smoke test
  (no unresolved libraries; the bundled interpreter and `_meshlab` start); it has not yet
  been tried on a real desktop. It needs a glibc at least as new as the one it was built
  against, so it is built in an `almalinux:9` container (glibc 2.34) and runs on Ubuntu
  22.04, Debian 12, RHEL 9 and their derivatives, and anything newer. That is as old as
  it can go: Qt's own Linux binaries, which it bundles, were built on RHEL 9 and need
  glibc 2.34 and `GLIBCXX_3.4.29` themselves. GCC 13, which TextureConsolidation's helpers
  are tested with, comes from `gcc-toolset-13`, whose libstdc++ links what is newer than
  the system's GCC 11 into the binaries, so nothing needs a libstdc++ newer than Qt's
  floor. On an older system an `AppRun` hook written by `scripts/package-linux-appimage.sh`
  says which glibc is needed (in a dialog too, through zenity or kdialog) instead of the
  loader's list of missing symbol versions. History: built on `ubuntu-22.04`, then on
  `ubuntu-24.04` from 2026-10 for its GCC 13, which shut out 22.04 (glibc 2.39) until a
  user report on 22.04 brought it to AlmaLinux 9 in 2026-11. The file has to be made
  executable after download (`chmod +x`). Flatpak later for discoverability, and for
  systems older than glibc 2.34.
- Nightly and beta channels as public GitHub pre-releases: designed, not built. Actions
  artifacts need a GitHub login, so testers cannot use them.
- `tests.yml` is manual on purpose: it restores the packaging job's vcpkg cache and the
  repository's cache budget is shared. Revisit if tests should gate pull requests.
- Move the signing secrets into a protected `release` environment with required
  reviewers.
- Publish the wheels to PyPI. `pymeshlab2` is not registered there yet. The
  recommended route is a trusted publisher (PyPI → the project → Publishing, naming
  this repository and `release.yml`) and a `pypa/gh-action-pypi-publish` job after
  `publish`, run from a protected environment so a person approves each upload.
- Linux wheels: `wheels.yml` builds macOS and Windows only. A manylinux build needs
  Qt and the vcpkg tree inside cibuildwheel's container.
