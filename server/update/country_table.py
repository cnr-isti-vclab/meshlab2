#!/usr/bin/env python3
"""Build data/country.bin, the IP-to-country table latest.php reads.

The source is DB-IP's "IP to Country Lite" (CC BY 4.0, attribution required: "IP
geolocation by DB-IP", https://db-ip.com), refreshed at the start of every month and
downloadable without an account:

    server/update/country_table.py dbip-country-lite-YYYY-MM.csv.gz data/country.bin

then upload data/country.bin into update/data/ on the server. A table a few months old
is still almost entirely right -- country assignments move slowly -- so a missed refresh
costs accuracy, never the count.

The output is a flat array of 18-byte records sorted by address: the first address of a
range as 16 bytes (IPv4 as IPv4-mapped IPv6, ::ffff:a.b.c.d, so one search covers both
families) followed by a two-letter country code, "--" where nobody is assigned. A
record holds until the next one begins, so gaps get a "--" record of their own and
adjacent ranges of one country are merged. latest.php binary-searches it with fseek:
about twenty reads of 18 bytes, no library, no extension.
"""
import csv
import gzip
import ipaddress
import sys

UNKNOWN = b"--"

# Where IPv4 lands once mapped: ::ffff:0.0.0.0 to ::ffff:255.255.255.255. DB-IP's IPv6
# section has ranges spanning it (its first is "::" to "1fff:...", unassigned); the IPv4
# section is the authority there, so IPv6 ranges are cut around it.
MAPPED_FIRST = 0xFFFF << 32
MAPPED_LAST = MAPPED_FIRST + (1 << 32) - 1


def mapped(text):
    """The range's ends as integers, plus whether it came from the IPv4 section."""
    address = ipaddress.ip_address(text)
    if address.version == 4:
        return MAPPED_FIRST + int(address), True
    return int(address), False


def pieces(start, end, is_v4):
    if is_v4 or end < MAPPED_FIRST or start > MAPPED_LAST:
        return [(start, end)]
    return [(s, e) for s, e in ((start, MAPPED_FIRST - 1), (MAPPED_LAST + 1, end)) if s <= e]


def main(source, target):
    ranges = []
    with gzip.open(source, "rt", newline="") as rows:
        for start, end, country in csv.reader(rows):
            code = country.encode("ascii")
            if len(code) != 2 or not code.isalpha() or code == b"ZZ":
                code = UNKNOWN
            (first, is_v4), (last, _) = mapped(start), mapped(end)
            for piece in pieces(first, last, is_v4):
                ranges.append((*piece, code.upper()))
    ranges.sort()

    records = []
    cursor = 0  # first address not yet covered
    for start, end, code in ranges:
        if start < cursor:
            raise SystemExit(f"overlapping ranges at {ipaddress.IPv6Address(start)}")
        if start > cursor and (not records or records[-1][1] != UNKNOWN):
            records.append((cursor, UNKNOWN))
        if not records or records[-1][1] != code:
            records.append((start, code))
        cursor = end + 1
    if cursor < 1 << 128 and records[-1][1] != UNKNOWN:
        records.append((cursor, UNKNOWN))

    with open(target, "wb") as out:
        for start, code in records:
            out.write(start.to_bytes(16, "big") + code)
    countries = len({code for _, code in records} - {UNKNOWN})
    print(f"{target}: {len(records)} records, {countries} countries")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(sys.argv[1], sys.argv[2])
