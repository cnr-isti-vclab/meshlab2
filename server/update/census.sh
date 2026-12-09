#!/bin/sh
# Pulls MeshLab's install census and reports it. The endpoint is census.php; the counts
# come from latest.php. See docs/design/release_process.md.
#
#   ./census.sh                       the standing reports
#   ./census.sh "SELECT ..."          any SQL, against the same database
#   MESHLAB2_CENSUS_DB=census.sqlite ./census.sh      keep the file afterwards
#
# The key goes in ~/.meshlab2-census-key (chmod 600), or MESHLAB2_CENSUS_KEY. It is
# never passed as an argument: curl's argv is visible to every process on the machine,
# so the header is handed over on stdin instead.
set -eu

URL=${MESHLAB2_CENSUS_URL:-https://www.meshlab.net/update/census.php}
KEYFILE=${MESHLAB2_CENSUS_KEYFILE:-$HOME/.meshlab2-census-key}

if [ -n "${MESHLAB2_CENSUS_KEY:-}" ]; then
    KEY=$MESHLAB2_CENSUS_KEY
elif [ -r "$KEYFILE" ]; then
    KEY=$(tr -d '\n\r' < "$KEYFILE")
else
    echo "census.sh: no key. Put it in $KEYFILE (chmod 600) or set MESHLAB2_CENSUS_KEY." >&2
    exit 2
fi

if [ -n "${MESHLAB2_CENSUS_DB:-}" ]; then
    DB=$MESHLAB2_CENSUS_DB
else
    DB=$(mktemp -t census)
    trap 'rm -f "$DB"' EXIT INT TERM
fi

STATUS=$(curl --config - <<EOF
url = "$URL"
header = "X-Census-Key: $KEY"
output = "$DB"
silent
show-error
write-out = "%{http_code}"
EOF
)

if [ "$STATUS" != 200 ]; then
    case $STATUS in
        404) echo "census.sh: refused ($STATUS) -- wrong key, or census.php is not deployed." >&2 ;;
        503) echo "census.sh: no census yet ($STATUS) -- is data/ writable on the server?" >&2 ;;
        *)   echo "census.sh: HTTP $STATUS from $URL" >&2 ;;
    esac
    exit 1
fi

# A truncated or substituted body gives "file is not a database" three lines later,
# which says nothing useful. Check the magic instead.
if [ "$(dd if="$DB" bs=15 count=1 2>/dev/null)" != "SQLite format 3" ]; then
    echo "census.sh: $URL did not return a SQLite database." >&2
    exit 1
fi

if [ $# -gt 0 ]; then
    exec sqlite3 -box "$DB" "$1"
fi

echo "== installs per day (last 30) =="
sqlite3 -box "$DB" \
    "SELECT day, SUM(n) AS installs FROM census GROUP BY day ORDER BY day DESC LIMIT 30;"

echo
echo "== what is being run (last 30 days) =="
sqlite3 -box "$DB" \
    "SELECT version, os, arch, SUM(n) AS installs FROM census
     WHERE day >= date('now','-30 days')
     GROUP BY version, os, arch ORDER BY installs DESC;"

echo
echo "== uptake, by day and version (last 60 days) =="
sqlite3 -box "$DB" \
    "SELECT day, version, SUM(n) AS n FROM census
     WHERE day >= date('now','-60 days')
     GROUP BY day, version ORDER BY day DESC, n DESC;"

echo
echo "== countries, by month (last 3 months; install-days, not crossed with anything) =="
sqlite3 -box "$DB" \
    "SELECT month, country, n FROM countries
     WHERE month >= strftime('%Y-%m', 'now', '-2 months')
     ORDER BY month DESC, n DESC;"
