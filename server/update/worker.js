// MeshLab's update endpoint: the one request a running MeshLab makes of us, and the
// install census that rides on it.
//
// It answers GET /v1/latest.json with the newest published release, and counts the
// request. That is the whole service. The client it serves is src/ui/updatecheck.{h,cpp};
// the design, and what this must never grow into, is in
// docs/design/release_process.md and docs/design/proposals/usage_statistics.md.
//
// Three properties this file exists to keep:
//
//   1. Nothing per-person is stored. Counters only -- no row per request, no identifier,
//      no cookie, no IP, nothing joinable. The client sends no identifier, and this must
//      not invent one.
//   2. GitHub stays the single source of truth. The answer is derived from GitHub's own
//      releases/latest, cached for a few minutes, so publishing a draft release by hand
//      still propagates on its own and there is no second manifest to maintain.
//   3. Being down is survivable. The client falls back to the release asset on GitHub, so
//      a failure here costs a count, never the user's answer. That is why this may return
//      503 rather than trying to be clever.

const PATH = "/v1/latest.json";

// Every value below arrives as a query parameter from the open internet, and Analytics
// Engine samples and bills by cardinality. Anything off the allowlist becomes "other",
// so nobody can inflate the dataset -- or our bill -- by inventing values.
const VERSION = /^[0-9]{4}\.[0-9]{1,2}(\.[0-9]+)*$/;
const PLATFORMS = new Set(["macos", "windows", "linux", "other"]);
const ARCHITECTURES = new Set(["arm64", "x86_64", "other"]);

// Country is wanted as a marginal distribution and nothing more (usage_statistics.md
// 3.6), so it goes to its own dataset with no key that could join it back to the version
// and platform counts: a cell like "one install in San Marino on linux/arm64" must not be
// constructible. A distribution also needs a sample rather than a census, so it is
// written for a tenth of requests, which keeps the write budget at about one data point
// per request.
const COUNTRY_SAMPLE = 0.1;

// One upstream request per edge per interval, shared by every client that edge serves.
// Nowhere near GitHub's unauthenticated rate limit even with every edge missing at once.
const UPSTREAM_TTL_SECONDS = 300;

function allowed(value, set) {
  return set.has(value) ? value : "other";
}

function cleanVersion(value) {
  return typeof value === "string" && value.length <= 16 && VERSION.test(value)
    ? value
    : "other";
}

// Counters, written before the answer is fetched: the census must not depend on GitHub
// being up, and an install that falls back to GitHub still ran today. writeDataPoint is
// non-blocking and needs no await.
function count(env, url, request) {
  const version = cleanVersion(url.searchParams.get("v"));

  env.CENSUS.writeDataPoint({
    blobs: [
      version,
      allowed(url.searchParams.get("os"), PLATFORMS),
      allowed(url.searchParams.get("arch"), ARCHITECTURES),
    ],
    doubles: [1],
    // The sampling key. Per version, so a version only a few people still run is not
    // sampled away behind a popular one -- the upgrade curve's tail is the interesting
    // part. Analytics Engine takes exactly one index.
    indexes: [version],
  });

  if (Math.random() < COUNTRY_SAMPLE) {
    // Cloudflare derives this from the connecting address at the edge; the address
    // itself is never read, never logged and never leaves this function's reach.
    // "T1" is Tor, and an unknown origin has none at all.
    const country = request.cf?.country ?? "XX";
    env.COUNTRY.writeDataPoint({
      blobs: [country],
      doubles: [1],
      indexes: ["country"],
    });
  }
}

// GitHub's releases/latest already excludes drafts and prereleases, which is what makes
// "publish the draft by hand" the switch that announces a release.
async function latestRelease(env) {
  const response = await fetch(
    `https://api.github.com/repos/${env.GITHUB_REPO}/releases/latest`,
    {
      headers: {
        // GitHub refuses API requests without one. Constant and ours: no header from
        // the client is ever forwarded upstream.
        "user-agent": "meshlab-update-endpoint",
        accept: "application/vnd.github+json",
      },
      cf: { cacheTtl: UPSTREAM_TTL_SECONDS, cacheEverything: true },
    },
  );
  if (!response.ok)
    return null;

  const release = await response.json();
  if (typeof release?.tag_name !== "string")
    return null;

  // Exactly the two fields the client reads, and no more: the reply is 200 bytes rather
  // than the tens of kilobytes GitHub's own object carries. The client parses this and a
  // raw GitHub release object with one parser, which is why the names are GitHub's.
  return { tag_name: release.tag_name, html_url: release.html_url };
}

function plain(status, body) {
  return new Response(`${body}\n`, {
    status,
    headers: { "content-type": "text/plain; charset=utf-8", "cache-control": "no-store" },
  });
}

export default {
  async fetch(request, env) {
    const url = new URL(request.url);

    if (request.method !== "GET" && request.method !== "HEAD")
      return plain(405, "Method not allowed");
    if (url.pathname !== PATH)
      return plain(404, "Not found");

    count(env, url, request);

    const release = await latestRelease(env);
    if (!release)
      return plain(503, "Upstream unavailable");

    return new Response(JSON.stringify(release), {
      headers: {
        "content-type": "application/json; charset=utf-8",
        // A cached answer is a request that was never counted, so nothing may cache
        // this: not an intermediary, and not a Cloudflare cache rule anybody is tempted
        // to add later. There is deliberately no ETag either -- a per-client one would
        // be a supercookie, which is the one thing this endpoint must never hand out.
        "cache-control": "no-store",
      },
    });
  },
};
