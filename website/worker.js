// The site's Worker: static pages from dist/ (ASSETS), plus /api/visits, the
// visit count of the last 30 days from Cloudflare Web Analytics, for the
// homepage. Only /api/* comes here first (wrangler.jsonc run_worker_first);
// everything else is served straight from the assets.
//
// Secrets (dashboard: the Worker -> Settings -> Variables and Secrets, type
// Secret; never in the repo). Secrets, not plain variables, also for the two
// IDs: a deploy from the repo keeps secrets but drops dashboard variables.
//   CF_API_TOKEN     API token with Account -> Account Analytics -> Read
//   CF_ACCOUNT_ID    the account ID (32 hex)
//   CF_WA_SITE_TAG   the Web Analytics site's tag (32 hex): in the address
//                    bar on the site's Web Analytics page, siteTag~in=...
// Without them /api/visits answers 503 and the homepage leaves the count out.

const DAYS = 30;
const CACHE_S = 600;                 // Cloudflare is asked at most every 10 minutes
const GRAPHQL = "https://api.cloudflare.com/client/v4/graphql";
const HEX32 = /^[0-9a-f]{32}$/;

const json = (body, status = 200, maxAge = 0) =>
  new Response(JSON.stringify(body), {
    status,
    headers: {
      "Content-Type": "application/json; charset=utf-8",
      "Cache-Control": maxAge ? `public, max-age=${maxAge}` : "no-store",
    },
  });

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
  return json({ ok: true, days: DAYS, visits: g?.sum?.visits ?? 0, pageviews: g?.count ?? 0 }, 200, CACHE_S);
}

export default {
  async fetch(request, env, ctx) {
    const url = new URL(request.url);
    if (url.pathname === "/api/visits") {
      if (request.method !== "GET" && request.method !== "HEAD") return json({ ok: false, error: "GET only" }, 405);
      // one answer per CACHE_S for everyone (the edge cache; a no-op on workers.dev)
      const cache = caches.default;
      const key = new Request(`${url.origin}/api/visits`);
      let res = await cache.match(key);
      if (!res) {
        res = await visits(env);
        if (res.ok) ctx.waitUntil(cache.put(key, res.clone()));
      }
      return res;
    }
    if (url.pathname.startsWith("/api/")) return json({ ok: false, error: "not found" }, 404);
    return env.ASSETS.fetch(request);
  },
};
