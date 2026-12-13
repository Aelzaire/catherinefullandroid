// Never take an address or timestamp from the body.
const languages = ["en","fr","de","it","es","ja","zh-TW","ko","ru"];
const encoder = new TextEncoder();
const reply = (status, text="") => new Response(text, {
  status, headers: {"Cache-Control":"no-store", "Content-Type":"text/plain"}
});

async function fingerprint(secret, id, ip) {
  const key = await crypto.subtle.importKey("raw", encoder.encode(secret),
    {name:"HMAC", hash:"SHA-256"}, false, ["sign"]);
  const bytes = await crypto.subtle.sign("HMAC", key, encoder.encode(id+"|"+ip));
  return btoa(String.fromCharCode(...new Uint8Array(bytes)));
}

export default {
  async scheduled(_, env) {
    await env.DB.prepare("DELETE FROM vote_limits WHERE expires<=unixepoch()").run();
  },
  async fetch(req, env) {
    if (req.method !== "POST" || new URL(req.url).pathname !== "/vote" ||
        req.headers.get("Content-Type") !== "application/octet-stream")
      return reply(403);
    const ip = req.headers.get("CF-Connecting-IP");
    if (!ip || !env.PEPPER || !/^[3456]$/.test(req.headers.get("Content-Length")))
      return reply(400);
    const body = await req.text();
    if (!/^(?:[2-9]|[1-8][0-9]|9[0-7]),[0-8],[01]$/.test(body)) return reply(400);
    const [id, lang, answer] = body.split(",").map(Number);
    const locale = languages[lang];
    const digest = await fingerprint(env.PEPPER,id,ip);
    const now = Math.floor(Date.now()/1000);
    // D1 batch is transactional. A racing duplicate sees the first claim.
    const db = env.DB;
    const duration = Number(env.VOTE_INTERVAL);
    if (!Number.isSafeInteger(duration) || duration <= 0) return reply(503);
    const [,,result] = await db.batch([
      db.prepare(`UPDATE polls SET first_votes=first_votes+?,second_votes=second_votes+?
        WHERE id=? AND locale=? AND NOT EXISTS
        (SELECT 1 FROM vote_limits WHERE id=? AND digest=? AND expires>?)`)
        .bind(1-answer,answer,id,locale,id,digest,now),
      db.prepare(`INSERT INTO vote_limits(id,digest,expires) VALUES(?,?,?)
        ON CONFLICT(id,digest) DO UPDATE SET expires=excluded.expires WHERE expires<=?`)
        .bind(id,digest,now+duration,now),
      db.prepare("SELECT a,b FROM poll_results WHERE id=? AND locale=?").bind(id,locale)
    ]);
    const row = result.results[0];
    if (!row) return reply(503);
    const total = row.a+row.b;
    if (total < (Number(env.MIN_VOTES) || 10)) return reply(200, [id,lang,0,0].join(","));
    return reply(200,[id,lang,row.a,total].join(","));
  }
};
