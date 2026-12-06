<?php
declare(strict_types=1);

// MeshLab's update endpoint: the one request a running MeshLab makes of us, and the
// install census that rides on it. Deployed at https://www.meshlab.net/update/v1/latest.json,
// in the update/ folder of the Topweb+ space that also serves the website; .htaccess does
// the routing.
//
// The client is src/ui/updatecheck.{h,cpp}; the design, and what this must never grow
// into, is docs/design/release_process.md and docs/design/proposals/usage_statistics.md.
// The address is ours rather than a provider's, so whatever serves it can be replaced
// without touching a shipped binary -- keep the path and the two response fields and
// nothing in the field has to know.
//
// Four properties this file exists to keep:
//
//   1. Nothing per-person is stored. Counters keyed by (day, version, os, arch) and
//      nothing else -- no identifier, no address, no finer time than the day. A full
//      dump of the database would reveal nothing about anybody.
//   2. GitHub stays the single source of truth. The answer comes from GitHub's own
//      releases/latest, cached, so publishing a draft by hand still propagates and
//      there is no second manifest to maintain.
//   3. Counting must never cost the user their answer. Every database failure is
//      swallowed; the reply does not depend on the counter having worked.
//   4. Being down is survivable. The client falls back to the release asset on GitHub
//      by itself, so a failure here costs a count, never the user's answer.

const GITHUB_REPO  = 'cnr-isti-vclab/meshlab2';
const CENSUS_DB    = __DIR__ . '/data/census.sqlite';
const UPSTREAM_FILE = __DIR__ . '/data/latest.json';

// How long GitHub's answer is reused. One upstream request per interval, nowhere near
// GitHub's unauthenticated rate limit however much traffic arrives.
const UPSTREAM_TTL = 300;

// If GitHub cannot be reached, a slightly stale answer beats none: the alternative is
// the client making a second request to GitHub itself. Past this, say nothing.
const STALE_MAX = 86400;

// Every value below arrives as a query parameter from the open internet. Anything off
// the allowlist becomes "other", so nobody can fill the table with invented rows.
const PLATFORMS     = ['macos', 'windows', 'linux', 'other'];
const ARCHITECTURES = ['arm64', 'x86_64', 'other'];

function cleanVersion(mixed $value): string
{
    return is_string($value)
        && strlen($value) <= 16
        && preg_match('/^[0-9]{4}\.[0-9]{1,2}(\.[0-9]+)*$/', $value) === 1
            ? $value
            : 'other';
}

function allowed(mixed $value, array $set): string
{
    return is_string($value) && in_array($value, $set, true) ? $value : 'other';
}

// Counters only, at day granularity: usage_statistics.md 3.3 wants no timestamp finer
// than the question needs, and the question is "how many installs, of what, per day".
function countRequest(string $version, string $os, string $arch): void
{
    try {
        $db = new PDO('sqlite:' . CENSUS_DB, null, null, [
            PDO::ATTR_ERRMODE => PDO::ERRMODE_EXCEPTION,
        ]);
        // WAL so a read never blocks the counting write; a short busy timeout so a
        // concurrent writer waits rather than failing outright.
        $db->exec('PRAGMA journal_mode = WAL');
        $db->exec('PRAGMA busy_timeout = 2000');
        $db->exec(
            'CREATE TABLE IF NOT EXISTS census (
                 day     TEXT    NOT NULL,
                 version TEXT    NOT NULL,
                 os      TEXT    NOT NULL,
                 arch    TEXT    NOT NULL,
                 n       INTEGER NOT NULL DEFAULT 0,
                 PRIMARY KEY (day, version, os, arch)
             ) WITHOUT ROWID'
        );
        $db->prepare(
            'INSERT INTO census (day, version, os, arch, n) VALUES (?, ?, ?, ?, 1)
             ON CONFLICT (day, version, os, arch) DO UPDATE SET n = n + 1'
        )->execute([gmdate('Y-m-d'), $version, $os, $arch]);
    } catch (Throwable) {
        // Deliberately silent. A census that cannot be written is a lost count; a
        // request that fails because of it would be a lost answer, which is worse.
    }
}

function readCache(): ?array
{
    $raw = @file_get_contents(UPSTREAM_FILE);
    if ($raw === false) {
        return null;
    }
    $cache = json_decode($raw, true);
    return is_array($cache) && isset($cache['at'], $cache['release']) ? $cache : null;
}

// GitHub's releases/latest already excludes drafts and prereleases, which is what makes
// "publish the draft by hand" the switch that announces a release.
function fetchRelease(): ?array
{
    $handle = curl_init('https://api.github.com/repos/' . GITHUB_REPO . '/releases/latest');
    curl_setopt_array($handle, [
        CURLOPT_RETURNTRANSFER => true,
        // Must not outlive the client's own ten-second timeout, let alone hang a
        // request on shared hosting.
        CURLOPT_CONNECTTIMEOUT => 3,
        CURLOPT_TIMEOUT        => 5,
        CURLOPT_HTTPHEADER     => [
            // GitHub refuses API requests without one. Constant and ours: no header
            // from the client is ever forwarded upstream.
            'User-Agent: meshlab-update-endpoint',
            'Accept: application/vnd.github+json',
        ],
    ]);
    $body   = curl_exec($handle);
    $status = curl_getinfo($handle, CURLINFO_RESPONSE_CODE);
    curl_close($handle);

    if (!is_string($body) || $status !== 200) {
        return null;
    }
    $release = json_decode($body, true);
    if (!is_array($release) || !isset($release['tag_name']) || !is_string($release['tag_name'])) {
        return null;
    }

    // Exactly the two fields the client reads, so the reply is 200 bytes rather than
    // the tens of kilobytes GitHub's own object carries. The names are GitHub's because
    // the client parses this and a raw GitHub release object with one parser.
    return [
        'tag_name' => $release['tag_name'],
        'html_url' => is_string($release['html_url'] ?? null) ? $release['html_url'] : '',
    ];
}

function latestRelease(): ?array
{
    $cache = readCache();
    if ($cache !== null && $cache['at'] + UPSTREAM_TTL > time()) {
        return $cache['release'];
    }

    $fresh = fetchRelease();
    if ($fresh !== null) {
        @file_put_contents(
            UPSTREAM_FILE,
            json_encode(['at' => time(), 'release' => $fresh]),
            LOCK_EX
        );
        return $fresh;
    }

    return $cache !== null && $cache['at'] + STALE_MAX > time() ? $cache['release'] : null;
}

function plain(int $status, string $message): never
{
    http_response_code($status);
    header('Content-Type: text/plain; charset=utf-8');
    header('Cache-Control: no-store');
    echo $message, "\n";
    exit;
}

// PHP announces its version by default, which is a free gift to anyone scanning for
// vulnerable installs and tells the client nothing it needs.
header_remove('X-Powered-By');

$method = $_SERVER['REQUEST_METHOD'] ?? 'GET';
if ($method !== 'GET' && $method !== 'HEAD') {
    plain(405, 'Method not allowed');
}

// Counted before the answer is fetched: the census must not depend on GitHub being up,
// and an install that ends up falling back still ran today.
countRequest(
    cleanVersion($_GET['v'] ?? null),
    allowed($_GET['os'] ?? null, PLATFORMS),
    allowed($_GET['arch'] ?? null, ARCHITECTURES)
);

$release = latestRelease();
if ($release === null) {
    plain(503, 'Upstream unavailable');
}

header('Content-Type: application/json; charset=utf-8');
// A cached answer is a request that was never counted, so nothing may cache this. There
// is deliberately no ETag either -- a per-client one would be a supercookie, the one
// thing this endpoint must never hand out.
header('Cache-Control: no-store');
echo json_encode($release, JSON_UNESCAPED_SLASHES), "\n";
