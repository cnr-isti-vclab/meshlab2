# Branches and Releases

How code moves from a change to a published build. The workflows are in
`.github/workflows/`; this document is the reasoning behind them.

> **Status.** The workflows and both branches exist, Linux builds and passes its tests, and
> releases are tagged (`2026.11`, `2026.11.1`, `2026.12`). Windows code signing, a
> desktop-tested Linux package and the nightly/beta channels do not exist yet — see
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

`wheels.yml` builds `pymeshlab2` on macOS arm64 and Windows x64 with cibuildwheel and on
Linux x86_64 in the AppImage's `almalinux:9` container (`auditwheel`, tag
`manylinux_2_34`: Qt's glibc 2.34 is the floor), and runs `python/tests` against the
wheel. The extension is built against the stable ABI
(`STABLE_ABI` in `src/python/CMakeLists.txt`, `wheel.py-api` in `pyproject.toml`), so
one `cp312-abi3` wheel per platform serves every CPython from 3.12 on; 3.11, end of life
in 2027, is not supported. Its settings are
in `pyproject.toml` (`[tool.cibuildwheel]`), so a local `cibuildwheel` run builds the
same thing. The wheel's version is `MESHLAB2_VERSION`, read by scikit-build-core, so a
tagged release and its wheels always agree.

It runs on a release tag (called by `release.yml`), by hand, and on `devel` pushes that
touch the bindings or the packaging (`src/python`, `python/`, `pyproject.toml`,
`vcpkg.json`, the macOS repair script). Plugin changes do not trigger it: the
application workflows already build every plugin on every push.

The wheels are attached to the draft release; they do not reach PyPI on their own.
Uploading is a separate, deliberate step: run `pypi.yml` by hand (Actions → Publish to
PyPI), choosing the index and the run whose artifacts hold the wheels — a Python Wheels
run for a trial on `testpypi`, the release run for `pypi`. It uses trusted publishing, so
no token is stored: each index has a publisher registered for `cnr-isti-vclab/meshlab2`,
workflow `pypi.yml`, and a GitHub environment of the index's name (`testpypi`, `pypi`)
whose required reviewers approve each upload. A version number is used up by the first
upload even if the files are deleted, so try `testpypi` first; the wheels' artifacts
expire after 14 days.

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
| Primary | `https://www.meshlab.net/update/v1/latest.json?v=&os=&arch=` | yes | we are down |
| Fallback | `.../releases/latest/download/update.json` | no | GitHub is down |

The primary is a small handler on a host we own, and its counters are MeshLab's install
census — see [usage_statistics.md](proposals/usage_statistics.md), tier 0. The address is
the only part a shipped binary cannot be talked out of, so it is on the project's own
website rather than a vendor's: whatever serves `www.meshlab.net` can be replaced with a
DNS change.

The fallback is written by `release.yml` and attached to the release, so there is no
manifest to keep in step with anything — `latest` resolves itself. It is deliberately
**not** `api.github.com`, which is capped at 60 requests an hour per IP shared with every
other unauthenticated caller behind that address; a university NAT can exhaust that. A
release asset carries no such cap. It only becomes reachable once the draft release is
published by hand, which is the behaviour we want.

Both answer with the same two fields — the fallback *is* a GitHub release object — so one
parser serves both.

**Both resolve "latest" as GitHub does: the newest release that is neither a draft nor a
prerelease.** That is the behaviour we want from drafts, and a trap with prereleases: as
long as every release is ticked *pre-release*, `releases/latest` is a 404, the endpoint
answers 503 and the fallback asset does not resolve, so no install is ever told anything.
Both 2026.11 and 2026.11.1 are ticked that way today, which is why nothing is announced
yet. **A release meant for everyone must not be marked pre-release.** Changing that
definition is not an option: `releases/latest/download/` is GitHub's own behaviour, so the
fallback could not follow the endpoint anywhere else.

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

`server/update/` — `latest.php` and `census.php` plus two `.htaccess` files, in the
`update/` folder of the Tophost **Topweb+** space that also serves the website,
`www.meshlab.net`. `latest.php`
counts the request and replies with the newest release, taken from GitHub's own
`releases/latest` and cached for five minutes, so publishing a draft by hand still
propagates on its own and GitHub stays the single source of truth.

Counters are SQLite, keyed by `(day, version, os, arch)` — roughly 25 000 rows a year at
any scale, because that is versions x platforms x days and not users. No identifier, no
address, no time finer than the day, so a full dump of the file would say nothing about
anybody. The database itself is denied over HTTP; `census.php` is the one way in, and it
is what the secret guards.

Three properties the code is built around, each worth keeping through any edit:

- **Counting must never cost the user their answer.** Every database failure is
  swallowed. Verified: with GitHub returning 404, the request still answered 503 *and*
  recorded its row.
- **Query parameters are allowlisted before they become rows**, so nobody can fill the
  table with invented versions. A path-traversal string and a 500-digit version both land
  as `other`.
- **A stale answer beats none.** If GitHub cannot be reached, the last cached release is
  served for up to a day — the alternative costs the client a second request to GitHub
  itself. Past that, 503, and the client falls back on its own.

Deploying is an upload: `latest.php`, `census.php` and `.htaccess` into `update/` under
the space's document root, `data/.htaccess` and the generated `country.bin` (see
[Country](#country)) into a writable `update/data/` beside them.

The website is the rest of that document root, deployed from the
[`mlweb`](https://github.com/cnr-isti-vclab/mlweb) repository by its own workflow, which
uploads and never deletes, and excludes `update/` — so the census inside it is out of
its reach twice over. The two share a host because Tophost issues certificates only for a
space that both `meshlab.net` and `www.meshlab.net` point at, and never for a third-level
name: an endpoint on `update.meshlab.net` could not have HTTPS there, and a path under the
website can.

Three things about that space that cost an evening to find out:

- **Both redirects are Tophost's, not ours.** `meshlab.net` → `www` happens at their front
  server, and HTTP → HTTPS is the panel's *Redirect automatico*. That switch stops working
  as soon as the document root has its own `.htaccess`, and a hand-written replacement
  must test `%{HTTP:X-Forwarded-Proto}`: TLS ends before Apache, so `%{HTTPS}` is never
  `on` and a rule on it loops. The website therefore carries no root `.htaccess`;
  `update/.htaccess` is below the root and does not count.
- **Nothing else may be called `update/`, and the website's `data/` is not the census's.**
  The site has its own `data/` (sample meshes, and the mirror of third-party sources the
  legacy build downloads from); the census lives in `update/data/`, whose deny-all
  `.htaccess` would hide anything else put beside it.
- **The FTP server sends its certificate without the intermediate** (RapidSSL TLS RSA CA
  G1), so a verifying client fails with "unable to get local issuer certificate". Add the
  intermediate, fetched from the address in the certificate's AIA field, to the trusted
  set (`ssl:ca-file` in lftp) rather than turning verification off — the mlweb workflow
  does exactly that. Use the host name `w-04.th.seeweb.it`, which the certificate covers;
  `ftp.meshlab.net` does not match it.

#### Reading the census

Once, to create the secret — on the server, into the directory HTTP cannot reach, and
never into the repository:

```sh
openssl rand -hex 32 > data/census.key
```

Keep a copy in `~/.meshlab2-census-key` (`chmod 600`) on the machine that reads. Then:

```sh
server/update/census.sh                          # three standing reports
server/update/census.sh "SELECT ... FROM census" # anything else
```

`census.php` authenticates, checkpoints, and streams the whole database; `census.sh`
pulls it to a temporary file and runs `sqlite3` locally. It hands over the database
rather than computed summaries on purpose — the questions worth asking change, and SQL
against a 100 kB file answers them without the endpoint growing a field each time.

Three things that are deliberate, and cheap to undo by accident:

- **The key travels in `X-Census-Key`, never a query parameter.** Apache logs the request
  line verbatim, so a key in the URL lands in the host's access log, the shell history
  and any `Referer`. `census.sh` passes it to curl on stdin for the same reason: `argv`
  is world-readable.
- **Every refusal is an identical 404** — no key, wrong key, unreadable key file, wrong
  method. An unauthenticated caller cannot even confirm the path exists. A `503` means
  the key was right and there is no database yet, which is a permissions problem on
  `data/`.
- **A key under 32 characters is refused rather than used**, so a truncated or empty
  `census.key` fails closed instead of opening the endpoint to everyone.

`census.sqlite` is also readable over FTP, which is the fallback if PHP ever stops
serving. Take `census.sqlite*`, not just the one file: `latest.php` is in WAL mode and
closes cleanly on every request, so the main file is normally complete, but a copy taken
mid-request or after an unclean exit can miss the tail. `census.php` checkpoints first
and has no such edge.

Two things the endpoint must never do. It must not sit behind a cache, which would absorb
the requests the count depends on; it sends `Cache-Control: no-store`. And it must not
hand out a per-client `ETag`, which would be a supercookie — any `ETag` must be
content-derived and identical for every caller.

#### Country

`latest.php` looks the request's address up in `data/country.bin` and increments
`countries(month, country, n)` — its own table, as `usage_statistics.md` 3.6 requires,
with no column shared with `census` and so nothing to join on. The address is used for
that lookup in memory and never written. Over HTTPS it is not `REMOTE_ADDR`, which is the
front server's loopback (`127.0.0.2`): that server appends the client's address as the
last entry of `X-Forwarded-For`, and only that entry is trusted — measured with a probe,
since everything before it is the client's own to write. Two choices keep the table
harmless:

- **By month, not by day.** A daily country count could be lined up against the daily
  census at low volumes — the one Linux install of a day, and the one country that gained
  a count that day. Monthly totals answer the translation question just as well.
- **Crossed with nothing.** Not version, not platform: 3.6's marginal distribution, and
  no more. Like the census, the count is install-days, not installs.

`country.bin` is built from DB-IP's *IP to Country Lite* (CC BY 4.0 — the privacy notice
and any published figure credit "IP geolocation by DB-IP"), which needs no account,
unlike MaxMind's GeoLite2. Refreshing it is manual, and cheap to forget — a table a few
months old is still almost entirely right:

```sh
curl -fO https://download.db-ip.com/free/dbip-country-lite-$(date +%Y-%m).csv.gz
server/update/country_table.py dbip-country-lite-$(date +%Y-%m).csv.gz country.bin
# upload country.bin into update/data/
```

Without the file every request counts as `--` and nothing else changes; a request whose
address has no country (private, reserved, unassigned) counts as `--` too.

#### What this hosting does not give us

**Access logs are the host's.** Apache records the client address for every request, on
Seeweb's retention, not ours. 3.7's promise is about what *we* store, and remains true;
the privacy notice has to say the hosting provider keeps transient logs like any web
server. Worth asking Tophost what that retention actually is, so the notice can state it.

#### If this hosting ever has to be left

A CDN edge worker was the other candidate, written and deployed nowhere — better free
tier, country for nothing, no machine to patch. Binding it to a name of ours needs that
name's zone on the CDN, and Tophost, which registered `meshlab.net`, cannot delegate its
nameservers; the remaining routes were a second domain to carry the zone or transferring
`meshlab.net` to another registrar. Moving the website here instead cost nothing, reused
the PHP already written and tested, and keeps every processor inside the EU, which is a
materially shorter privacy notice for a public authority than one naming a US processor.

Nothing about that is permanent. **The address is ours, so moving is a DNS change and no
shipped binary notices** — which is the whole reason the client asks a name of ours
rather than a provider's. Whatever replaces this has two obligations and no others: serve
`/update/v1/latest.json` with `tag_name` and `html_url`, and count without keeping anything
per-person. The code is not kept around for that day: a copy nobody runs and nobody tests
is wrong the moment `latest.php` is fixed, and 90 lines rewritten against the then-current
file will match, where a stale copy would not.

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
- Publish the wheels to PyPI: `pypi.yml` is written, not yet run. Needs the pending
  publishers on test.pypi.org and pypi.org (separate accounts) and the `testpypi` and
  `pypi` environments with required reviewers. Then a first trial upload, and a test
  install with `pip install --index-url https://test.pypi.org/simple/
  --extra-index-url https://pypi.org/simple/ pymeshlab2`.
- Linux wheels: built since 2026-12 in `wheels.yml`, not yet seen to pass. It reuses the
  AppImage job's container, Qt, vcpkg archives and helper cache; `auditwheel repair`
  decides the platform tag and fails if a symbol is newer than glibc 2.34. Unproven:
  whether the helper executables are repaired too, and whether the wheel imports on a
  system without Qt's GL libraries (the `newer-pythons` job tries it on a plain Ubuntu).
  Linux aarch64 is not built.
