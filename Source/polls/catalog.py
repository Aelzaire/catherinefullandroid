"""Generate a private localized SQLite catalogue and text-free Cloudflare D1 seed."""
from pathlib import Path
import argparse
import sqlite3
import struct

LANG = dict(E="en", F="fr", G="de", I="it", S="es", J="ja", C="zh-TW", K="ko", R="ru")
# Pool identifiers denote meanings, never regions. English is the implicit default.
VARIANTS = {
    15: {"FGI": "seduction", "SJCK": "falling-for-pursuer", "R": "likes-flattery"},
    20: {"JCK": "crush"},
    31: {"JCK": "past-partners"},
    39: {"JCK": "opposite-sex"},
    59: {"JC": "argument", "K": "caught-cheating", "R": "cheating-occurred"},
    71: {"FIJCK": "unknown-road", "GS": "unfamiliar-territory"},
    75: {"IJK": "unreviewed", "C": "unreleased"},
    88: {"JCK": "go-to-loved-one"},
}


def seed():
    locales = ",".join(f"('{lang}')" for lang in LANG.values())
    cases = []
    for q, variants in VARIANTS.items():
        seen = {"E"}
        for codes, meaning in variants.items():
            assert not seen.intersection(codes) and 2 <= q <= 97
            seen.update(codes)
            langs = ",".join(f"'{LANG[c]}'" for c in codes)
            cases.append(f" WHEN id={q} AND locale IN ({langs}) THEN '{meaning}'")
    rules = "\n".join(cases)
    return f"""CREATE TABLE IF NOT EXISTS polls(
 id INTEGER NOT NULL CHECK(id BETWEEN 2 AND 97),
 locale TEXT NOT NULL, pool TEXT NOT NULL,
 first_votes INTEGER NOT NULL DEFAULT 0 CHECK(first_votes>=0),
 second_votes INTEGER NOT NULL DEFAULT 0 CHECK(second_votes>=0),
 PRIMARY KEY(id,locale));
WITH RECURSIVE questions(id) AS (VALUES(2) UNION ALL SELECT id+1 FROM questions WHERE id<97),
 languages(locale) AS (VALUES {locales})
INSERT INTO polls(id,locale,pool)
SELECT id,locale,CASE
{rules}
 ELSE 'western' END FROM questions CROSS JOIN languages WHERE true
ON CONFLICT(id,locale) DO UPDATE SET pool=excluded.pool WHERE pool<>excluded.pool;
CREATE TABLE IF NOT EXISTS vote_limits(
 id INTEGER NOT NULL CHECK(id BETWEEN 2 AND 97),
 digest TEXT NOT NULL, expires INTEGER NOT NULL,
 PRIMARY KEY(id,digest));
CREATE INDEX IF NOT EXISTS expiry ON vote_limits(expires);
CREATE VIEW IF NOT EXISTS poll_results AS
 SELECT id,locale,pool,
 sum(first_votes) OVER (PARTITION BY id,pool) AS a,
 sum(second_votes) OVER (PARTITION BY id,pool) AS b
 FROM polls;
"""


def read(path):
    pac = path.read_bytes()
    start = pac.index(b"EX2B", pac.index(b"dbMfZangeQA"))
    table = pac[start:start+struct.unpack_from("<I", pac, start+4)[0]]
    def string(index):
        pos = 0x247c + index*4
        pos += struct.unpack_from("<I", table, pos)[0]
        end = pos
        while end+2 <= len(table) and table[end:end+2] != b"\0\0":
            end += 2
        value = table[pos:end].decode("utf-16le").strip()
        if not value or end+2 > len(table):
            raise ValueError((path, index))
        return value
    rows = {}
    for slot in range(210):
        offset = 80+slot*44
        q, _, _, _, prompt, a, b = struct.unpack_from("<7I", table, offset)
        if q < 2:
            continue
        assert q not in rows and (prompt,a,b) == (3*q,3*q+1,3*q+2)
        rows[q] = (slot, string(prompt), string(a), string(b))
    assert sorted(rows) == list(range(2,98))
    return table[80:0x2468], rows


def build(folder):
    def file(code, version="1.0"):
        if code == "R":
            return folder/"RUE_database.pac"
        region = "japanese" if code=="J" else "chinese-korean" if code in "CK" else "western"
        prefix = "" if code=="J" else code+"_"
        return folder/f"{version} {region}_keyfree-database-{prefix}database.pac"
    ref = read(file("E"))[0]
    with sqlite3.connect(folder/"confessional.sqlite3") as db:
        db.executescript(seed())
        db.execute("""CREATE TABLE IF NOT EXISTS localized(
          id INTEGER, locale TEXT, slot INTEGER, prompt TEXT, answer_a TEXT, answer_b TEXT,
          PRIMARY KEY(id,locale), UNIQUE(slot,locale))""")
        for code, locale in LANG.items():
            meta, rows = read(file(code))
            assert meta == ref
            if code in "EFGIS":
                assert read(file(code, "1.01")) == (meta, rows)
            db.executemany("INSERT OR REPLACE INTO localized VALUES(?,?,?,?,?,?)",
                           [(q,locale,*row) for q,row in rows.items()])
        print(db.execute("SELECT count(*) FROM localized JOIN polls USING(id,locale)").fetchone())
        print(db.execute("SELECT count(*) FROM (SELECT DISTINCT id,pool FROM polls)").fetchone())


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("folder", type=Path, nargs="?")
    args = parser.parse_args()
    if args.folder:
        build(args.folder)
    else:
        print(seed())
