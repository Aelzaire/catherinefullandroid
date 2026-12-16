import sqlite3
import unittest
from catalog import LANG, VARIANTS, seed


class PollGroups(unittest.TestCase):
    def test_every_mapping_and_reseed(self):
        db = sqlite3.connect(":memory:")
        db.executescript(seed())
        self.assertEqual(db.execute("SELECT count(*) FROM polls").fetchone(), (864,))
        db.execute("UPDATE polls SET first_votes=2 WHERE locale='en'")
        db.execute("UPDATE polls SET second_votes=3 WHERE locale='ja'")
        db.executescript(seed())
        for q,locale,a,b in db.execute("SELECT id,locale,a,b FROM poll_results"):
            variants = VARIANTS.get(q,{})
            def pool(lang):
                return next((meaning for codes,meaning in variants.items()
                             if lang in [LANG[c] for c in codes]),"western")
            self.assertEqual(a, 2 if pool(locale)=="western" else 0)
            self.assertEqual(b, 3 if pool(locale)==pool("ja") else 0)
        def result(q,lang):
            return db.execute("SELECT a,b FROM poll_results WHERE id=? AND locale=?",(q,lang)).fetchone()
        self.assertEqual(result(2,"ko"),(2,3))
        self.assertEqual(result(59,"zh-TW"),(0,3))
        self.assertEqual(result(59,"ko"),(0,0))
        self.assertEqual(result(59,"fr"),(2,0))
        self.assertEqual(result(75,"it"),(0,3))


if __name__=="__main__":
    unittest.main()
