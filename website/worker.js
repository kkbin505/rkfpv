// rkfpv.com: the static site (dist/, served by the assets binding) plus a small API.
// Only /api/* runs this code (run_worker_first in wrangler.jsonc); every other path is a file.
//
//   GET  /api/visits                   visits of the last 30 days (Cloudflare Web Analytics), for the homepage
//   GET  /api/guestbook                approved messages, newest first (?before=<id> for older)
//   POST /api/guestbook                {name, message, contact?, lang, token} -> pending, shown after review
//   GET  /api/guestbook/admin          (Authorization: Bearer ADMIN_TOKEN) ?status=pending|approved|hidden&before=<id>
//   POST /api/guestbook/admin          {id, action: approve|hide|delete|reply|delete_sender, reply?}
//                                      or {action: delete_pending}
//
// Bindings: DB (D1), ASSETS. Secrets (dashboard: the Worker -> Settings -> Variables and Secrets,
// type Secret; a deploy from the repo keeps secrets but drops plain dashboard variables):
//   TURNSTILE_SECRET   Turnstile's Secret Key
//   ADMIN_TOKEN        the review page's password, at least 16 characters
//   CF_API_TOKEN       API token with Account -> Account Analytics -> Read
//   CF_ACCOUNT_ID      the account ID (32 hex)
//   CF_WA_SITE_TAG     the Web Analytics site's tag (32 hex): siteTag~in=... on its dashboard page
// Without the guestbook's two, posting and the admin API answer 503; without the other three,
// /api/visits answers 503 and the homepage leaves the count out.

const LIMITS = { name: 40, message: 1000, contact: 100, reply: 1000 };
const PAGE = 30;
const ADMIN_PAGE = 100;
const ADMIN_TOKEN_MIN = 16;
const RATE = { count: 3, seconds: 600 };   // per visitor: an IPv4 address or an IPv6 /64
const MAX_PENDING = 200;                    // a flood can't fill the database
// where the Turnstile check must have been solved (not checked with Cloudflare's test keys)
const HOSTS = ["rkfpv.com", "www.rkfpv.com"];
const TEST_KEY = /^[123]x0000/;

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
  // the key of the visitor hashes: a new random one every day, deleted after two, so
  // a stored hash can't be turned back into an address, not even with the database
  `CREATE TABLE IF NOT EXISTS salts (day INTEGER PRIMARY KEY, salt TEXT NOT NULL)`,
];
let schemaReady = false;

const json = (obj, status = 200, maxAge = 0) =>
  new Response(JSON.stringify(obj), {
    status,
    headers: {
      "content-type": "application/json; charset=utf-8",
      "cache-control": maxAge ? `public, max-age=${maxAge}` : "no-store",
    },
  });

const now = () => Math.floor(Date.now() / 1000);
const hex = (bytes) => [...bytes].map((b) => b.toString(16).padStart(2, "0")).join("");

// trim, drop control and direction-changing characters (keep newlines and the joiners
// that combined emoji need), collapse 3+ blank lines
function clean(v, max) {
  if (typeof v !== "string") return "";
  v = v.replace(/\r\n?/g, "\n")
    .replace(/[\u0000-\u0009\u000b-\u001f\u007f\u200b\u200e\u200f\u202a-\u202e\u2066-\u2069\ufeff]/g, "");
  v = v.replace(/\n{3,}/g, "\n\n").trim();
  return [...v].length > max ? null : v;   // null = too long (counted in characters, not UTF-16 units)
}

async function ensureSchema(env) {
  if (schemaReady) return;
  await env.DB.batch(SCHEMA.map((s) => env.DB.prepare(s)));
  schemaReady = true;
}

// one visitor: an IPv4 address, or the /64 network of an IPv6 address (a home or a
// phone gets a whole /64 and can use any address in it)
function visitorKey(ip) {
  if (!ip.includes(":")) return ip;
  const last = ip.slice(ip.lastIndexOf(":") + 1);
  if (last.includes(".")) return last;                 // ::ffff:1.2.3.4
  const [head, tail] = ip.split("::");
  const h = head ? head.split(":") : [];
  const t = tail === undefined ? [] : tail ? tail.split(":") : [];
  const full = tail === undefined ? h : [...h, ...Array(Math.max(0, 8 - h.length - t.length)).fill("0"), ...t];
  return full.slice(0, 4).map((x) => (parseInt(x, 16) || 0).toString(16)).join(":") + "::/64";
}

async function hmacHex(key, text) {
  const k = await crypto.subtle.importKey("raw", new TextEncoder().encode(key), { name: "HMAC", hash: "SHA-256" }, false, ["sign"]);
  return hex(new Uint8Array(await crypto.subtle.sign("HMAC", k, new TextEncoder().encode(text))));
}

// today's and yesterday's salt (a visitor's posts just before midnight still count)
async function salts(env) {
  const day = Math.floor(Date.now() / 86400e3);
  await env.DB.batch([
    env.DB.prepare("INSERT OR IGNORE INTO salts (day, salt) VALUES (?, ?)").bind(day, hex(crypto.getRandomValues(new Uint8Array(32)))),
    env.DB.prepare("DELETE FROM salts WHERE day < ?").bind(day - 1),
  ]);
  const { results } = await env.DB.prepare("SELECT day, salt FROM salts WHERE day >= ? ORDER BY day DESC").bind(day - 1).all();
  return results.map((r) => r.salt);
}

function sameSecret(a, b) {
  if (typeof a !== "string" || typeof b !== "string") return false;
  let d = a.length ^ b.length;
  for (let i = 0; i < b.length; i++) d |= (a.charCodeAt(i) || 0) ^ b.charCodeAt(i);
  return d === 0;
}

const adminToken = (env) => (env.ADMIN_TOKEN && env.ADMIN_TOKEN.length >= ADMIN_TOKEN_MIN ? env.ADMIN_TOKEN : null);

async function turnstileOk(env, token, ip) {
  if (typeof token !== "string" || !token || token.length > 2048) return false;
  const form = new FormData();
  form.append("secret", env.TURNSTILE_SECRET);
  form.append("response", token);
  if (ip) form.append("remoteip", ip);
  const r = await fetch("https://challenges.cloudflare.com/turnstile/v0/siteverify", { method: "POST", body: form });
  const v = await r.json().catch(() => ({}));
  if (v.success !== true) return false;
  // solved on this site, not on another page that uses the same widget
  return TEST_KEY.test(env.TURNSTILE_SECRET) || HOSTS.includes(v.hostname);
}

async function readJson(req, maxBytes) {
  const n = parseInt(req.headers.get("content-length") || "0", 10);
  if (n > maxBytes) return null;
  const text = await req.text();
  if (text.length > maxBytes) return null;
  try { return JSON.parse(text); } catch { return null; }
}

// ---------------------------------------------------------------- guestbook

async function list(env, url) {
  const before = parseInt(url.searchParams.get("before") || "0", 10);
  const q = before > 0
    ? env.DB.prepare("SELECT id, created, name, message, lang, reply, replied FROM messages WHERE status = 'approved' AND id < ? ORDER BY id DESC LIMIT ?").bind(before, PAGE + 1)
    : env.DB.prepare("SELECT id, created, name, message, lang, reply, replied FROM messages WHERE status = 'approved' ORDER BY id DESC LIMIT ?").bind(PAGE + 1);
  const { results } = await q.all();
  return json({ ok: true, messages: results.slice(0, PAGE), more: results.length > PAGE });
}

async function post(req, env) {
  if (!env.TURNSTILE_SECRET || !adminToken(env)) return json({ ok: false, error: "not_configured" }, 503);
  const b = await readJson(req, 8192);
  if (!b || typeof b !== "object") return json({ ok: false, error: "bad_request" }, 400);
  // a field people don't see (and browsers don't autofill): bots fill it in. Pretend it worked.
  if (b.hpf) return json({ ok: true, pending: true });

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
  // the address itself is never stored; the hash only while the message waits for review
  const keys = ip ? await salts(env) : [];
  const hashes = await Promise.all(keys.map((s) => hmacHex(s, visitorKey(ip))));
  const ipHash = hashes[0] || "";
  const prev = hashes[1] || ipHash;
  const t = now();
  // the limits are checked inside the INSERT itself, so posts sent at the same moment
  // can't all slip past them
  const r = await env.DB.prepare(
    `INSERT INTO messages (created, name, message, contact, lang, status, ip_hash)
     SELECT ?1, ?2, ?3, ?4, ?5, 'pending', ?6
     WHERE (?6 = '' OR (SELECT COUNT(*) FROM messages WHERE ip_hash IN (?6, ?10) AND created > ?7) < ?8)
       AND (SELECT COUNT(*) FROM messages WHERE status = 'pending') < ?9`
  ).bind(t, name, message, contact, lang, ipHash, t - RATE.seconds, RATE.count, MAX_PENDING, prev).run();
  if (r.meta.changes === 1) return json({ ok: true, pending: true });
  const recent = ipHash
    ? await env.DB.prepare("SELECT COUNT(*) AS n FROM messages WHERE ip_hash IN (?, ?) AND created > ?").bind(ipHash, prev, t - RATE.seconds).first("n")
    : 0;
  return recent >= RATE.count ? json({ ok: false, error: "rate" }, 429) : json({ ok: false, error: "busy" }, 503);
}

async function admin(req, env, url) {
  const token = adminToken(env);
  if (!token) return json({ ok: false, error: "not_configured" }, 503);
  const auth = req.headers.get("Authorization") || "";
  if (!sameSecret(auth.replace(/^Bearer\s+/i, ""), token)) return json({ ok: false, error: "auth" }, 401);
  await ensureSchema(env);

  if (req.method === "GET") {
    const status = ["pending", "approved", "hidden"].includes(url.searchParams.get("status")) ? url.searchParams.get("status") : "pending";
    const before = parseInt(url.searchParams.get("before") || "0", 10);
    // sender = pending messages from the same visitor (the hash itself is not sent)
    const { results } = await env.DB.prepare(
      `SELECT id, created, name, message, contact, lang, status, reply, replied,
         CASE WHEN ip_hash = '' THEN 1 ELSE (SELECT COUNT(*) FROM messages m WHERE m.status = 'pending' AND m.ip_hash = messages.ip_hash) END AS sender
       FROM messages WHERE status = ?1 AND (?2 = 0 OR id < ?2) ORDER BY id DESC LIMIT ?3`
    ).bind(status, before > 0 ? before : 0, ADMIN_PAGE + 1).all();
    const counts = await env.DB.prepare("SELECT status, COUNT(*) AS n FROM messages GROUP BY status").all();
    return json({ ok: true, messages: results.slice(0, ADMIN_PAGE), more: results.length > ADMIN_PAGE, counts: Object.fromEntries(counts.results.map((r) => [r.status, r.n])) });
  }
  if (req.method !== "POST") return json({ ok: false, error: "method" }, 405);

  const b = await readJson(req, 8192);
  if (!b || typeof b !== "object") return json({ ok: false, error: "bad_request" }, 400);
  if (b.action === "delete_pending") {
    const r = await env.DB.prepare("DELETE FROM messages WHERE status = 'pending'").run();
    return json({ ok: true, changed: r.meta.changes });
  }
  const id = Number.isInteger(b.id) ? b.id : 0;
  if (!id) return json({ ok: false, error: "bad_request" }, 400);
  let stmt;
  switch (b.action) {
    // reviewed: the visitor hash is no longer needed
    case "approve": stmt = env.DB.prepare("UPDATE messages SET status = 'approved', ip_hash = '' WHERE id = ?").bind(id); break;
    case "hide": stmt = env.DB.prepare("UPDATE messages SET status = 'hidden', ip_hash = '' WHERE id = ?").bind(id); break;
    case "delete": stmt = env.DB.prepare("DELETE FROM messages WHERE id = ?").bind(id); break;
    // every pending message from the visitor who sent this one (a flood)
    case "delete_sender": stmt = env.DB.prepare(
      `DELETE FROM messages WHERE id = ?1 OR (status = 'pending' AND ip_hash != ''
         AND ip_hash = (SELECT ip_hash FROM messages WHERE id = ?1))`).bind(id); break;
    case "reply": {
      const reply = clean(b.reply || "", LIMITS.reply);
      if (reply === null) return json({ ok: false, error: "reply" }, 400);
      // replying also publishes the message; an empty reply removes the reply
      stmt = env.DB.prepare("UPDATE messages SET reply = ?, replied = ?, status = 'approved', ip_hash = '' WHERE id = ?").bind(reply, reply ? now() : null, id);
      break;
    }
    default: return json({ ok: false, error: "action" }, 400);
  }
  const r = await stmt.run();
  return json({ ok: true, changed: r.meta.changes });
}

// ---------------------------------------------------------------- visits

const DAYS = 30;
const VISITS_CACHE_S = 600;          // Cloudflare is asked at most every 10 minutes
const GRAPHQL = "https://api.cloudflare.com/client/v4/graphql";
const HEX32 = /^[0-9a-f]{32}$/;

async function visits(env) {
  const account = (env.CF_ACCOUNT_ID || "").trim().toLowerCase();
  const site = (env.CF_WA_SITE_TAG || "").trim().toLowerCase();
  if (!env.CF_API_TOKEN || !account || !site) return json({ ok: false, error: "not_configured" }, 503);
  if (!HEX32.test(account) || !HEX32.test(site)) {
    return json({ ok: false, error: "CF_ACCOUNT_ID / CF_WA_SITE_TAG: 32 hex digits expected" }, 503);
  }
  const until = new Date();
  const since = new Date(until.getTime() - DAYS * 86400e3);
  // values checked above (hex) or made here (ISO times): safe inline
  const query = `{ viewer { accounts(filter: { accountTag: "${account}" }) {
    rumPageloadEventsAdaptiveGroups(limit: 1, filter: {
      siteTag: "${site}", datetime_geq: "${since.toISOString()}", datetime_lt: "${until.toISOString()}" }) {
      count
      sum { visits }
    } } } }`;
  let r, body;
  try {
    r = await fetch(env.CF_GRAPHQL_URL || GRAPHQL, {
      method: "POST",
      headers: { Authorization: `Bearer ${env.CF_API_TOKEN}`, "Content-Type": "application/json" },
      body: JSON.stringify({ query }),
    });
    body = await r.json();
  } catch (e) {
    return json({ ok: false, error: `analytics API: ${e.message || e}` }, 502);
  }
  if (!r.ok || body.errors?.length) {
    // the API's own message (wrong field, no permission, ...): no token in it
    const msg = body.errors?.map((x) => x.message).join("; ") || `HTTP ${r.status}`;
    return json({ ok: false, error: `analytics API: ${msg}`.slice(0, 500) }, 502);
  }
  const g = body.data?.viewer?.accounts?.[0]?.rumPageloadEventsAdaptiveGroups?.[0];
  return json({ ok: true, days: DAYS, visits: g?.sum?.visits ?? 0, pageviews: g?.count ?? 0 }, 200, VISITS_CACHE_S);
}

export default {
  async fetch(req, env, ctx) {
    const url = new URL(req.url);
    if (!url.pathname.startsWith("/api/")) return env.ASSETS.fetch(req);
    try {
      if (url.pathname === "/api/visits") {
        if (req.method !== "GET" && req.method !== "HEAD") return json({ ok: false, error: "method" }, 405);
        // one answer per VISITS_CACHE_S for everyone (the edge cache; a no-op on workers.dev)
        const key = new Request(`${url.origin}/api/visits`);
        let res = await caches.default.match(key);
        if (!res) {
          res = await visits(env);
          if (res.ok) ctx.waitUntil(caches.default.put(key, res.clone()));
        }
        return res;
      }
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
