#!/usr/bin/env python3
"""Build the rkfpv website (static HTML) from website/ into website/dist/.

    pip install -r website/requirements.txt
    python3 website/build.py                 # -> website/dist/
    python3 website/build.py --out DIR       # somewhere else
    python3 website/build.py --drafts        # also build posts marked draft: true
    python3 website/build.py --base /rkfpv/preview   # site served from a sub-path
    python3 -m http.server -d website/dist   # look at it on http://localhost:8000

Layout:
  site.json        site name, links and contact details
  updates.json     the homepage "Updates" list: releases, big PRs, videos (newest first; en + zh text)
  i18n.json        interface text per language (header, footer, labels)
  templates/       base.html (shared header/footer)
  templates/en/    page bodies in English (served at /)
  templates/zh/    page bodies in Chinese (served at /zh/)
  static/          copied as-is to the site root (css, favicon, images)
  posts/en/*.md    blog posts, English; posts/zh/*.md Chinese. Same file name = translations of each other
  posts/img/       images used by posts (both languages), served at /blog/img/

Only dependency: the `markdown` package (pinned in requirements.txt).
"""
import argparse
import datetime as dt
import html
import json
import os
import re
import shutil
import sys
import urllib.request

import markdown

HERE = os.path.dirname(os.path.abspath(__file__))


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def lookup(ctx, key):
    val = ctx
    for part in key.split("."):
        if not isinstance(val, dict) or part not in val:
            raise KeyError(key)
        val = val[part]
    return val


def render(tpl, ctx):
    """{{ key }} / {{ a.b }} substitution. Values are inserted as-is (HTML)."""
    def sub(m):
        try:
            return str(lookup(ctx, m.group(1)))
        except KeyError:
            sys.exit(f"template uses unknown key {{{{ {m.group(1)} }}}}")
    return re.sub(r"\{\{\s*([\w.]+)\s*\}\}", sub, tpl)


def parse_post(path):
    text = read(path)
    meta = {}
    m = re.match(r"^---\s*\n(.*?)\n---\s*\n", text, re.S)
    if m:
        for line in m.group(1).splitlines():
            if ":" in line and not line.lstrip().startswith("#"):
                k, v = line.split(":", 1)
                meta[k.strip()] = v.strip().strip('"').strip("'")
        text = text[m.end():]
    name = os.path.splitext(os.path.basename(path))[0]
    # 2026-12-14-some-title.md -> date from the name unless front matter has one
    dm = re.match(r"(\d{4}-\d{2}-\d{2})-(.+)", name)
    slug = meta.get("slug") or (dm.group(2) if dm else name)
    date = meta.get("date") or (dm.group(1) if dm else "")
    if not meta.get("title"):
        sys.exit(f"{path}: front matter needs a title")
    try:
        dt.date.fromisoformat(date)
    except ValueError:
        sys.exit(f"{path}: date must be YYYY-MM-DD (front matter or file name), got {date!r}")
    md = markdown.Markdown(extensions=["fenced_code", "tables", "toc", "sane_lists", "attr_list"])
    body = md.convert(text)
    tags = [t.strip() for t in meta.get("tags", "").strip("[]").split(",") if t.strip()]
    return {
        "slug": slug,
        "title": meta["title"],
        "date": date,
        "summary": meta.get("summary", ""),
        "cover": meta.get("cover", ""),
        "tags": tags,
        "draft": meta.get("draft", "").lower() in ("true", "yes", "1"),
        "body": body,
    }


LANGS = ["en", "zh"]          # first one is the default, served at the site root


def post_card(p, t):
    esc = html.escape
    if p["cover"]:
        cover = f'<img src="{esc(p["cover"])}" alt="" loading="lazy">'
    else:
        tag = esc(p["tags"][0]) if p["tags"] else "rkfpv"
        cover = f'<span class="cover-tag">{tag}</span>'
    return (
        f'<a class="post-card" href="{t["root"]}/blog/{esc(p["slug"])}/">'
        f'<div class="post-cover">{cover}</div>'
        f'<div class="post-meta"><time datetime="{p["date"]}">{p["date"]}</time></div>'
        f'<h3>{esc(p["title"])}</h3>'
        f'<p>{esc(p["summary"])}</p>'
        f'</a>'
    )


UPDATES_ON_HOME = 5

# release files that count as a download: the board images (not sources, checksums, split parts)
IMAGE_ASSET = re.compile(r"\.(img|img\.xz|zip)$")


def github_stats(site):
    """Stars and image downloads (all releases) from the GitHub API, baked into the
    homepage; the page refreshes them in the browser. None when GitHub can't be reached
    (offline build): the line then stays hidden until the browser fills it in."""
    repo = site["github"].rstrip("/").split("github.com/")[1]
    hdr = {"Accept": "application/vnd.github+json", "User-Agent": "rkfpv-site-build"}
    if os.environ.get("GITHUB_TOKEN"):
        hdr["Authorization"] = "Bearer " + os.environ["GITHUB_TOKEN"]
    def get(path):
        req = urllib.request.Request("https://api.github.com/repos/" + repo + path, headers=hdr)
        with urllib.request.urlopen(req, timeout=8) as r:
            return json.load(r)
    try:
        stars = get("")["stargazers_count"]
        rels = get("/releases?per_page=100")
        downloads = sum(a["download_count"] for r in rels for a in r["assets"] if IMAGE_ASSET.search(a["name"]))
        return {"repo": repo, "stars": stars, "downloads": downloads}
    except Exception as e:
        print(f"note: GitHub stats not baked in ({e}); the page fetches them itself", file=sys.stderr)
        return {"repo": repo, "stars": None, "downloads": None}


def stats_line(st, site, t):
    known = st["stars"] is not None
    num = lambda v: "" if v is None else f"{v:,}"
    return (f'<p class="stats" data-repo="{st["repo"]}"{"" if known else " hidden"}>'
            f'<a href="{site["github"]}/stargazers">★ <b data-stat="stars">{num(st["stars"])}</b> {t["stat_stars"]}</a>'
            f'<span aria-hidden="true">·</span>'
            f'<a href="{site["github"]}/releases">⬇ <b data-stat="downloads">{num(st["downloads"])}</b> {t["stat_downloads"]}</a>'
            # Cloudflare Web Analytics via worker.js (/api/visits): filled in by the page, hidden until then
            f'<span class="stat-visits" hidden><span aria-hidden="true">·</span> '
            f'<span>◉ <b data-stat="visits"></b> {t["stat_visits"]}</span></span></p>')


def update_item(u, t, lang):
    """One row of the homepage Updates list. u: an entry of updates.json."""
    esc = html.escape
    tx = u[lang]
    kind = esc(u["type"])
    thumb = (f'<a class="upd-thumb" href="{esc(u["url"])}"><img src="{esc(u["image"])}" alt="" loading="lazy"></a>'
             if u.get("image") else "")
    return (
        f'<li class="upd{" has-thumb" if thumb else ""}">{thumb}<div class="upd-body">'
        f'<div class="upd-meta"><span class="upd-tag upd-{kind}">{esc(t["upd_" + u["type"]])}</span>'
        f'<time datetime="{esc(u["date"])}">{esc(u["date"])}</time></div>'
        f'<h3><a href="{esc(u["url"])}">{esc(tx["title"])}</a></h3>'
        f'<p>{esc(tx["text"])}</p>'
        f'<a class="text-link" href="{esc(u["url"])}">{esc(tx["link"])} →</a>'
        f'</div></li>'
    )


def load_updates():
    path = os.path.join(HERE, "updates.json")
    ups = json.loads(read(path)) if os.path.exists(path) else []
    for u in ups:
        if u["type"] not in ("release", "video", "pr"):
            sys.exit(f"updates.json: unknown type {u['type']!r} (release, video, pr)")
        for lang in LANGS:
            if not all(u.get(lang, {}).get(k) for k in ("title", "text", "link")):
                sys.exit(f"updates.json: {u['url']}: needs {lang}.title, .text and .link")
    return sorted(ups, key=lambda u: u["date"], reverse=True)   # stable: same date keeps file order


def contact_list(site, t):
    c = site["contact"]
    esc = html.escape
    rows = []
    def row(icon, label, value_html):
        rows.append(f'<li><span class="ci">{icon}</span><div><b>{label}</b><span>{value_html}</span></div></li>')
    if c.get("email"):
        row("✉", t["c_email"], f'<a href="mailto:{esc(c["email"])}">{esc(c["email"])}</a>')
    row("⌥", t["c_github"], f'<a href="{site["github"]}/issues">{t["c_issue"]}</a>')
    if c.get("wechat"):
        row("💬", t["c_wechat"], esc(c["wechat"]))
    if c.get("qq_group"):
        row("👥", t["c_qq"], esc(c["qq_group"]))
    if c.get("bilibili"):
        row("▶", t["c_bilibili"], f'<a href="{esc(c["bilibili"])}">{esc(c["bilibili"])}</a>')
    if c.get("discord"):
        row("#", t["c_discord"], f'<a href="{esc(c["discord"])}">{esc(c["discord"])}</a>')
    return "\n".join(rows)


def rss(site, t, posts):
    base_url = site["url"].rstrip("/") + t["root"]
    items = []
    for p in posts[:20]:
        link = f'{base_url}/blog/{p["slug"]}/'
        pub = dt.datetime.fromisoformat(p["date"]).strftime("%a, %d %b %Y 00:00:00 +0000")
        items.append(
            f"<item><title>{html.escape(p['title'])}</title><link>{link}</link><guid>{link}</guid>"
            f"<pubDate>{pub}</pubDate><description>{html.escape(p['summary'])}</description></item>")
    return ('<?xml version="1.0" encoding="UTF-8"?>\n<rss version="2.0"><channel>'
            f'<title>rkfpv {html.escape(t["blog_title"])}</title><link>{base_url}/</link>'
            f'<description>{html.escape(t["description"])}</description><language>{t["html_lang"]}</language>'
            + "".join(items) + "</channel></rss>\n")


def load_posts(lang, drafts):
    d = os.path.join(HERE, "posts", lang)
    if not os.path.isdir(d):
        return []
    posts = [parse_post(os.path.join(d, f)) for f in sorted(os.listdir(d)) if f.endswith(".md")]
    posts = [p for p in posts if drafts or not p["draft"]]
    posts.sort(key=lambda p: p["date"], reverse=True)
    slugs = [p["slug"] for p in posts]
    if len(slugs) != len(set(slugs)):
        sys.exit(f"posts/{lang}: two posts have the same slug")
    return posts


def prefix_links(out, base):
    """Site-root links (href="/...", src="/...") -> base + link, for hosting under a sub-path."""
    for root, _, files in os.walk(out):
        for f in files:
            if f.endswith(".html"):
                path = os.path.join(root, f)
                text = re.sub(r'((?:href|src)=")/(?!/)', lambda m: m.group(1) + base + "/", read(path))
                write(path, text)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(HERE, "dist"))
    ap.add_argument("--drafts", action="store_true")
    ap.add_argument("--base", default="", help="serve from a sub-path, e.g. /rkfpv/preview (default: domain root)")
    args = ap.parse_args()
    out = os.path.abspath(args.out)

    site = json.loads(read(os.path.join(HERE, "site.json")))
    strings = json.loads(read(os.path.join(HERE, "i18n.json")))
    base = read(os.path.join(HERE, "templates", "base.html"))
    url = site["url"].rstrip("/")
    year = dt.date.today().year

    posts = {lang: load_posts(lang, args.drafts) for lang in LANGS}
    updates = load_updates()
    # Cloudflare's always-pass test key would reject every real visitor once the real
    # TURNSTILE_SECRET is set: a production build (Workers Builds sets WORKERS_CI) stops
    if os.environ.get("WORKERS_CI") and site.get("guestbook", {}).get("turnstile_sitekey", "").startswith(("1x0000", "2x0000", "3x0000")):
        sys.exit("site.json: guestbook.turnstile_sitekey is still a Cloudflare test key. Put the real Site Key in (README.md, 留言板).")
    if os.environ.get("WORKERS_CI") and "REPLACE-WITH-D1-DATABASE-ID" in read(os.path.join(HERE, "wrangler.jsonc")):
        sys.exit("wrangler.jsonc: the guestbook's D1 database_id is still the placeholder. Create the database first (README.md, 留言板).")
    stats = github_stats(site)
    slugs = {lang: {p["slug"] for p in posts[lang]} for lang in LANGS}

    if os.path.isdir(out):
        shutil.rmtree(out)
    shutil.copytree(os.path.join(HERE, "static"), out)
    if os.path.isdir(os.path.join(HERE, "posts", "img")):
        shutil.copytree(os.path.join(HERE, "posts", "img"), os.path.join(out, "blog", "img"))

    sitemap = []
    for lang in LANGS:
        t = strings[lang]
        other = [l for l in LANGS if l != lang][0]
        to = strings[other]
        tpl = lambda name: read(os.path.join(HERE, "templates", lang, name))
        common = {"site": site, "year": year, "t": t, "contact_list": contact_list(site, t)}

        def page(path, title, body, nav, description=None, og_type="website", other_path=None):
            """path is relative to the language root, e.g. "/blog/"."""
            other_path = other_path if other_path is not None else path
            full, other_full = t["root"] + path, to["root"] + other_path
            alternates = (f'<link rel="alternate" hreflang="{t["html_lang"]}" href="{url}{full}">\n'
                          f'<link rel="alternate" hreflang="{to["html_lang"]}" href="{url}{other_full}">')
            ctx = dict(common, body="\0BODY\0", page_title=html.escape(title),
                       description=html.escape(description or t["description"]),
                       og_type=og_type, canonical=url + full, alternates=alternates,
                       other_lang=to["html_lang"], other_lang_url=other_full,
                       nav_home="", nav_blog="", nav_guestbook="", nav_contact="")
            if nav:
                ctx[nav] = ' aria-current="page"'
            rel = full.strip("/")
            dest = os.path.join(out, rel, "index.html") if full.endswith("/") else os.path.join(out, rel)
            # body goes in after rendering, so "{{ }}" inside a post's code blocks stays as written
            write(dest, render(base, ctx).replace("\0BODY\0", body))
            if full.endswith("/"):
                sitemap.append(full)

        lp = posts[lang]
        none = f'<p class="muted">{t["no_posts"]}</p>'
        latest = "\n".join(post_card(p, t) for p in lp[:3]) or none
        page("/", f'rkfpv · {t["tagline"]}', render(tpl("index.html"), dict(common, latest_posts=latest,
                updates="\n".join(update_item(u, t, lang) for u in updates[:UPDATES_ON_HOME]),
                stats=stats_line(stats, site, t))), "nav_home")

        cards = "\n".join(post_card(p, t) for p in lp) or none
        page("/blog/", f'{t["blog_title"]} · rkfpv', render(tpl("blog.html"), dict(common, post_cards=cards)),
             "nav_blog", description=t["blog_desc"])

        for i, p in enumerate(lp):
            newer = lp[i - 1] if i > 0 else None
            older = lp[i + 1] if i + 1 < len(lp) else None
            links = []
            if older:
                links.append(f'<a class="prev" href="{t["root"]}/blog/{older["slug"]}/"><small>{t["older"]}</small>{html.escape(older["title"])}</a>')
            if newer:
                links.append(f'<a class="next" href="{t["root"]}/blog/{newer["slug"]}/"><small>{t["newer"]}</small>{html.escape(newer["title"])}</a>')
            tags = "".join(f'<span class="tag">{html.escape(x)}</span>' for x in p["tags"])
            body = render(tpl("post.html"), dict(common, title=html.escape(p["title"]), date=p["date"], tags=tags,
                                                  content=p["body"], post_nav="".join(links)))
            # the language switch goes to the translation when there is one, else to the other blog index
            other_path = f'/blog/{p["slug"]}/' if p["slug"] in slugs[other] else "/blog/"
            page(f'/blog/{p["slug"]}/', f'{p["title"]} · rkfpv', body, "nav_blog",
                 description=p["summary"] or None, og_type="article", other_path=other_path)

        page("/guestbook/", f'{t["guestbook_title"]} · rkfpv', render(tpl("guestbook.html"), common), "nav_guestbook",
             description=t["guestbook_desc"])
        page("/contact/", f'{t["contact_title"]} · rkfpv', render(tpl("contact.html"), common), "nav_contact",
             description=t["contact_desc"])
        page("/404.html", f'{t["notfound_title"]} · rkfpv', render(tpl("404.html"), common), None)
        write(os.path.join(out, t["root"].strip("/"), "feed.xml"), rss(site, t, lp))

    write(os.path.join(out, "sitemap.xml"),
          '<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">'
          + "".join(f'<url><loc>{url}{u}</loc></url>' for u in sitemap) + "</urlset>\n")
    write(os.path.join(out, "robots.txt"), f'User-agent: *\nAllow: /\nDisallow: /guestbook/admin/\nDisallow: /api/\nSitemap: {url}/sitemap.xml\n')

    if args.base:
        prefix_links(out, "/" + args.base.strip("/"))
    print("built " + ", ".join(f"{len(posts[l])} {l} post(s)" for l in LANGS) + f" -> {out}")


if __name__ == "__main__":
    main()
