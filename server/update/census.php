<?php
declare(strict_types=1);

// Hands the install census over for reading. Counting lives in latest.php; this file
// only reads, and exists so the database can be pulled without FTP.
//
// It streams the whole database rather than computed summaries, deliberately: the
// questions worth asking of it change (which build, which platform, how fast a release
// is taken up, how long the previous one lingers), and answering them in SQL locally
// costs nothing, where a summary endpoint would have to grow a new field every time.
// server/update/census.sh is the client.
//
// Why this is allowed to exist at all: the census holds counters keyed by day, version
// and platform, and nothing about anybody -- so the secret is not protecting people's
// data, it is keeping an administrative endpoint from being scraped or hammered. The
// numbers themselves are meant to be published (usage_statistics.md 8).

const CENSUS_DB  = __DIR__ . '/data/census.sqlite';
const CENSUS_KEY = __DIR__ . '/data/census.key';

// Long enough that guessing is hopeless, and refused rather than trusted if it is not:
// a short or empty key file must never become a working endpoint.
const MIN_KEY_LENGTH = 32;

// Unauthenticated callers are told nothing, not even that this path is a thing -- an
// identical 404 for a missing key, a wrong key and an unreadable key file.
function refuse(): never
{
    header('HTTP/1.1 404 Not Found');
    header('Content-Type: text/plain; charset=utf-8');
    header('Cache-Control: no-store');
    echo "Not found\n";
    exit;
}

header_remove('X-Powered-By');

if (($_SERVER['REQUEST_METHOD'] ?? 'GET') !== 'GET') {
    refuse();
}

// The header, never a query parameter: Apache writes the request line to the access log
// verbatim, so a key in the URL ends up on disk, in the shell history and in any
// Referer. Keeping it in a header is the whole reason this is not ?key=.
$offered = $_SERVER['HTTP_X_CENSUS_KEY'] ?? '';
$expected = is_readable(CENSUS_KEY) ? trim((string) file_get_contents(CENSUS_KEY)) : '';

if (strlen($expected) < MIN_KEY_LENGTH || !is_string($offered)
    || !hash_equals($expected, trim($offered))) {
    refuse();
}

if (!is_readable(CENSUS_DB)) {
    // Past the key, so being straight about it is useful rather than leaky: this is the
    // answer when the endpoint has never managed a write, which is a permissions problem
    // on data/ nine times out of ten.
    header('HTTP/1.1 503 Service Unavailable');
    header('Content-Type: text/plain; charset=utf-8');
    header('Cache-Control: no-store');
    echo "No census yet.\n";
    exit;
}

// latest.php writes in WAL mode but opens a connection per request, and the last
// connection to close checkpoints and removes the WAL -- so census.sqlite is normally
// complete on its own, and a -wal file is there only mid-request or after an unclean
// exit. Checkpointing here costs nothing and turns "normally" into a guarantee, which
// is the difference between this and copying the file off over FTP. A write arriving
// during the stream opens a fresh WAL and lands in the next pull; that costs a count in
// this report and nothing else.
try {
    $db = new PDO('sqlite:' . CENSUS_DB, null, null, [
        PDO::ATTR_ERRMODE => PDO::ERRMODE_EXCEPTION,
    ]);
    $db->exec('PRAGMA busy_timeout = 5000');
    $db->query('PRAGMA wal_checkpoint(TRUNCATE)');
    $db = null;
} catch (Throwable) {
    // Not fatal: an un-checkpointed database is still readable, it is only missing
    // whatever is in the WAL. Saying so beats refusing to answer.
    header('X-Census-Checkpoint: failed');
}

clearstatcache(true, CENSUS_DB);

header('Content-Type: application/vnd.sqlite3');
header('Content-Disposition: attachment; filename="census.sqlite"');
header('Content-Length: ' . (string) filesize(CENSUS_DB));
header('Cache-Control: no-store');
readfile(CENSUS_DB);
