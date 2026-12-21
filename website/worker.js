// rkfpv.com: the static site (dist/, served by the assets binding) plus the guestbook API.
// Only /api/* runs this code (run_worker_first in wrangler.jsonc); every other path is a file.
//
//   GET  /api/guestbook                approved messages, newest first (?before=<id> for older)
//   POST /api/guestbook                {name, message, contact?, lang, token} -> pending, shown after review
//   GET  /api/guestbook/admin          (Authorization: Bearer ADMIN_TOKEN) ?status=pending|approved|hidden&before=<id>
//   POST /api/guestbook/admin          {id, action: approve|hide|delete|reply, reply?}
//
// Bindings: DB (D1), ASSETS. Secrets: TURNSTILE_SECRET, ADMIN_TOKEN. Without them, posting and
// the admin API answer 503: nothing is accepted until the guestbook is set up.

const LIMITS = { name: 40, message: 1000, contact: 100, reply: 1000 };
const PAGE = 30;
const ADMIN_PAGE = 100;
const RATE = { count: 3, seconds: 600 };   // per visitor
const MAX_PENDING = 200;                    // a flood can't fill the database

const SCHEMA = [
  `CREATE TABLE IF NOT EXISTS messages (
     id INTEGER PRIMARY KEY AUTOINCREMENT,
     created INTEGER NOT NULL,
     name TEXT NOT NULL,
     message TEXT NOT NULL,
     contact TEXT NOT NULL DEFAULT '',
     lang TEXT NOT NULL DEFAULT 'en',
     status TEXT NOT NULL DEFAULT 'pending',
     reply TEXT NOT NULL DEFAULT '',
     replied INTEGER,
     ip_hash TEXT NOT NULL DEFAULT '')`,
  `CREATE INDEX IF NOT EXISTS messages_status ON messages (status, id)`,
  `CREATE INDEX IF NOT EXISTS messages_ip ON messages (ip_hash, created)`,
];
let schemaReady = false;

const json = (obj, status = 200) =>
  new Response(JSON.stringify(obj), {
    status,
    headers: { "content-type": "application/json; charset=utf-8", "cache-control": "no-store" },
  });

const now = () => Math.floor(Date.now() / 1000);

// trim, drop control characters (keep newlines), collapse 3+ blank lines
function clean(v, max) {
  if (typeof v !== "string") return "";
  v = v.replace(/\r\n?/g, "\n").replace(/[\u0000-\u0009\u000b-\u001f\u007f\u200b-\u200f\u202a-\u202e]/g, "");
  v = v.replace(/\n{3,}/g, "\n\n").trim();
  return [...v].length > max ? null : v;   // null = too long (counted in characters, not UTF-16 units)
}

async function ensureSchema(env) {
  if (schemaReady) return;
  await env.DB.batch(SCHEMA.map((s) => env.DB.prepare(s)));
  schemaReady = true;
}

async function hmacHex(key, text) {
  const k = await crypto.subtle.importKey("raw", new TextEncoder().encode(key), { name: "HMAC", hash: "SHA-256" }, false, ["sign"]);
  const sig = await crypto.subtle.sign("HMAC", k, new TextEncoder().encode(text));
  return [...new Uint8Array(sig)].map((b) => b.toString(16).padStart(2, "0")).join("");
}

function sameSecret(a, b) {
  if (typeof a !== "string" || typeof b !== "string" || a.length !== b.length) return false;
  let d = 0;
  for (let i = 0; i < a.length; i++) d |= a.charCodeAt(i) ^ b.charCodeAt(i);
  return d === 0;
}

async function turnstileOk(env, token, ip) {
  if (typeof token !== "string" || !token || token.length > 2048) return false;
  const form = new FormData();
  form.append("secret", env.TURNSTILE_SECRET);
  form.append("response", token);
  if (ip) form.append("remoteip", ip);
  const r = await fetch("https://challenges.cloudflare.com/turnstile/v0/siteverify", { method: "POST", body: form });
  const v = await r.json().catch(() => ({}));
  return v.success === true;
}

async function readJson(req, maxBytes) {
  const text = await req.text();
  if (text.length > maxBytes) return null;
  try { return JSON.parse(text); } catch { return null; }
}

async function list(env, url) {
  const before = parseInt(url.searchParams.get("before") || "0", 10);
  const q = before > 0
    ? env.DB.prepare("SELECT id, created, name, message, lang, reply, replied FROM messages WHERE status = 'approved' AND id < ? ORDER BY id DESC LIMIT ?").bind(before, PAGE + 1)
    : env.DB.prepare("SELECT id, created, name, message, lang, reply, replied FROM messages WHERE status = 'approved' ORDER BY id DESC LIMIT ?").bind(PAGE + 1);
  const { results } = await q.all();
  return json({ ok: true, messages: results.slice(0, PAGE), more: results.length > PAGE });
}

async function post(req, env) {
  if (!env.TURNSTILE_SECRET || !env.ADMIN_TOKEN) return json({ ok: false, error: "not_configured" }, 503);
  const b = await readJson(req, 8192);
  if (!b) return json({ ok: false, error: "bad_request" }, 400);
  // a field people don't see: bots fill it in. Pretend it worked.
  if (b.website) return json({ ok: true, pending: true });

  const name = clean(b.name, LIMITS.name);
  const message = clean(b.message, LIMITS.message);
  const contact = clean(b.contact || "", LIMITS.contact);
  const lang = b.lang === "zh" ? "zh" : "en";
  if (!name) return json({ ok: false, error: "name" }, 400);
  if (!message || [...message].length < 2) return json({ ok: false, error: "message" }, 400);
  if (contact === null) return json({ ok: false, error: "contact" }, 400);

  const ip = req.headers.get("CF-Connecting-IP") || "";
  if (!(await turnstileOk(env, b.token, ip))) return json({ ok: false, error: "captcha" }, 403);

  await ensureSchema(env);
  // the address itself is never stored: a keyed hash is enough to count posts per visitor
  const ipHash = ip ? await hmacHex(env.ADMIN_TOKEN, ip) : "";
  const t = now();
  // the limits are checked inside the INSERT itself, so posts sent at the same moment
  // can't all slip past them
  const r = await env.DB.prepare(
    `INSERT INTO messages (created, name, message, contact, lang, status, ip_hash)
     SELECT ?1, ?2, ?3, ?4, ?5, 'pending', ?6
     WHERE (?6 = '' OR (SELECT COUNT(*) FROM messages WHERE ip_hash = ?6 AND created > ?7) < ?8)
       AND (SELECT COUNT(*) FROM messages WHERE status = 'pending') < ?9`
  ).bind(t, name, message, contact, lang, ipHash, t - RATE.seconds, RATE.count, MAX_PENDING).run();
  if (r.meta.changes === 1) return json({ ok: true, pending: true });
  const recent = ipHash
    ? await env.DB.prepare("SELECT COUNT(*) AS n FROM messages WHERE ip_hash = ? AND created > ?").bind(ipHash, t - RATE.seconds).first("n")
    : 0;
  return recent >= RATE.count ? json({ ok: false, error: "rate" }, 429) : json({ ok: false, error: "busy" }, 503);
}

async function admin(req, env, url) {
  if (!env.ADMIN_TOKEN) return json({ ok: false, error: "not_configured" }, 503);
  const auth = req.headers.get("Authorization") || "";
  if (!sameSecret(auth.replace(/^Bearer\s+/i, ""), env.ADMIN_TOKEN)) return json({ ok: false, error: "auth" }, 401);
  await ensureSchema(env);

  if (req.method === "GET") {
    const status = ["pending", "approved", "hidden"].includes(url.searchParams.get("status")) ? url.searchParams.get("status") : "pending";
    const before = parseInt(url.searchParams.get("before") || "0", 10);
    const { results } = await env.DB.prepare(
      "SELECT id, created, name, message, contact, lang, status, reply, replied FROM messages WHERE status = ?1 AND (?2 = 0 OR id < ?2) ORDER BY id DESC LIMIT ?3"
    ).bind(status, before > 0 ? before : 0, ADMIN_PAGE + 1).all();
    const counts = await env.DB.prepare("SELECT status, COUNT(*) AS n FROM messages GROUP BY status").all();
    return json({ ok: true, messages: results.slice(0, ADMIN_PAGE), more: results.length > ADMIN_PAGE, counts: Object.fromEntries(counts.results.map((r) => [r.status, r.n])) });
  }
  if (req.method !== "POST") return json({ ok: false, error: "method" }, 405);

  const b = await readJson(req, 8192);
  const id = b && Number.isInteger(b.id) ? b.id : 0;
  if (!id) return json({ ok: false, error: "bad_request" }, 400);
  let stmt;
  switch (b.action) {
    case "approve": stmt = env.DB.prepare("UPDATE messages SET status = 'approved' WHERE id = ?").bind(id); break;
    case "hide": stmt = env.DB.prepare("UPDATE messages SET status = 'hidden' WHERE id = ?").bind(id); break;
    case "delete": stmt = env.DB.prepare("DELETE FROM messages WHERE id = ?").bind(id); break;
    case "reply": {
      const reply = clean(b.reply || "", LIMITS.reply);
      if (reply === null) return json({ ok: false, error: "reply" }, 400);
      // replying also publishes the message; an empty reply removes the reply
      stmt = env.DB.prepare("UPDATE messages SET reply = ?, replied = ?, status = 'approved' WHERE id = ?").bind(reply, reply ? now() : null, id);
      break;
    }
    default: return json({ ok: false, error: "action" }, 400);
  }
  const r = await stmt.run();
  return json({ ok: true, changed: r.meta.changes });
}

export default {
  async fetch(req, env) {
    const url = new URL(req.url);
    if (!url.pathname.startsWith("/api/")) return env.ASSETS.fetch(req);
    try {
      if (url.pathname === "/api/guestbook") {
        if (req.method === "GET") { await ensureSchema(env); return await list(env, url); }
        if (req.method === "POST") return await post(req, env);
        return json({ ok: false, error: "method" }, 405);
      }
      if (url.pathname === "/api/guestbook/admin") return await admin(req, env, url);
      return json({ ok: false, error: "not_found" }, 404);
    } catch (e) {
      console.error(e);
      return json({ ok: false, error: "server" }, 500);
    }
  },
};
