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
  templates/       base.html (shared header/footer) + one file per page
  static/          copied as-is to the site root (css, favicon, images)
  posts/*.md       blog posts; front matter between --- lines, see website/README.md
  posts/img/       images used by posts, served at /blog/img/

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


def post_card(p):
    esc = html.escape
    if p["cover"]:
        cover = f'<img src="{esc(p["cover"])}" alt="" loading="lazy">'
    else:
        tag = esc(p["tags"][0]) if p["tags"] else "rkfpv"
        cover = f'<span class="cover-tag">{tag}</span>'
    return (
        f'<a class="post-card" href="/blog/{esc(p["slug"])}/">'
        f'<div class="post-cover">{cover}</div>'
        f'<div class="post-meta"><time datetime="{p["date"]}">{p["date"]}</time></div>'
        f'<h3>{esc(p["title"])}</h3>'
        f'<p>{esc(p["summary"])}</p>'
        f'</a>'
    )


def contact_list(site):
    c = site["contact"]
    rows = []
    def row(icon, label, value_html):
        rows.append(f'<li><span class="ci">{icon}</span><div><b>{label}</b><span>{value_html}</span></div></li>')
    if c.get("email"):
        e = html.escape(c["email"])
        row("✉", "邮箱", f'<a href="mailto:{e}">{e}</a>')
    row("⌥", "GitHub", f'<a href="{site["github"]}/issues">提交 Issue</a>')
    if c.get("wechat"):
        row("💬", "微信", html.escape(c["wechat"]))
    if c.get("qq_group"):
        row("👥", "QQ 群", html.escape(c["qq_group"]))
    if c.get("bilibili"):
        row("▶", "B 站", f'<a href="{html.escape(c["bilibili"])}">{html.escape(c["bilibili"])}</a>')
    if c.get("discord"):
        row("#", "Discord", f'<a href="{html.escape(c["discord"])}">{html.escape(c["discord"])}</a>')
    return "\n".join(rows)


def rss(site, posts):
    items = []
    for p in posts[:20]:
        link = f'{site["url"].rstrip("/")}/blog/{p["slug"]}/'
        pub = dt.datetime.fromisoformat(p["date"]).strftime("%a, %d %b %Y 00:00:00 +0000")
        items.append(
            f"<item><title>{html.escape(p['title'])}</title><link>{link}</link><guid>{link}</guid>"
            f"<pubDate>{pub}</pubDate><description>{html.escape(p['summary'])}</description></item>")
    return ('<?xml version="1.0" encoding="UTF-8"?>\n<rss version="2.0"><channel>'
            f'<title>{html.escape(site["title"])} 技术博客</title><link>{site["url"]}</link>'
            f'<description>{html.escape(site["description"])}</description>'
            + "".join(items) + "</channel></rss>\n")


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
    base = read(os.path.join(HERE, "templates", "base.html"))
    tpl = lambda name: read(os.path.join(HERE, "templates", name))

    posts_dir = os.path.join(HERE, "posts")
    posts = [parse_post(os.path.join(posts_dir, f)) for f in sorted(os.listdir(posts_dir)) if f.endswith(".md")]
    posts = [p for p in posts if args.drafts or not p["draft"]]
    posts.sort(key=lambda p: p["date"], reverse=True)
    slugs = [p["slug"] for p in posts]
    if len(slugs) != len(set(slugs)):
        sys.exit("two posts have the same slug")

    if os.path.isdir(out):
        shutil.rmtree(out)
    shutil.copytree(os.path.join(HERE, "static"), out)
    if os.path.isdir(os.path.join(posts_dir, "img")):
        shutil.copytree(os.path.join(posts_dir, "img"), os.path.join(out, "blog", "img"))

    year = dt.date.today().year
    common = {"site": site, "year": year, "contact_list": contact_list(site)}

    def page(path, title, body, nav, description=None, og_type="website"):
        ctx = dict(common, body="\0BODY\0", page_title=html.escape(title),
                   description=html.escape(description or site["description"]),
                   og_type=og_type, canonical=site["url"].rstrip("/") + path,
                   nav_home="", nav_blog="", nav_contact="")
        ctx[nav] = ' aria-current="page"'
        dest = os.path.join(out, path.strip("/"), "index.html") if path.endswith("/") else os.path.join(out, path.strip("/"))
        # body goes in after rendering, so "{{ }}" inside a post's code blocks stays as written
        write(dest, render(base, ctx).replace("\0BODY\0", body))

    latest = "\n".join(post_card(p) for p in posts[:3]) or '<p class="muted">还没有文章。</p>'
    page("/", f'{site["title"]} · {site["tagline"]}', render(tpl("index.html"), dict(common, latest_posts=latest)), "nav_home")

    all_cards = "\n".join(post_card(p) for p in posts) or '<p class="muted">还没有文章。</p>'
    page("/blog/", f'技术博客 · {site["title"]}', render(tpl("blog.html"), dict(common, post_cards=all_cards)),
         "nav_blog", description="rkfpv 的开发记录：编码、无线链路、ISP 调试和硬件。")

    for i, p in enumerate(posts):
        newer = posts[i - 1] if i > 0 else None
        older = posts[i + 1] if i + 1 < len(posts) else None
        nav_links = []
        if older:
            nav_links.append(f'<a class="prev" href="/blog/{older["slug"]}/"><small>上一篇</small>{html.escape(older["title"])}</a>')
        if newer:
            nav_links.append(f'<a class="next" href="/blog/{newer["slug"]}/"><small>下一篇</small>{html.escape(newer["title"])}</a>')
        tags = "".join(f'<span class="tag">{html.escape(t)}</span>' for t in p["tags"])
        body = render(tpl("post.html"), dict(common, title=html.escape(p["title"]), date=p["date"], tags=tags,
                                              content=p["body"], post_nav="".join(nav_links)))
        page(f'/blog/{p["slug"]}/', f'{p["title"]} · {site["title"]}', body, "nav_blog",
             description=p["summary"] or None, og_type="article")

    page("/contact/", f'联系 · {site["title"]}', render(tpl("contact.html"), common), "nav_contact",
         description="联系 rkfpv：反馈问题、参与开发、交流。")
    page("/404.html", f'页面不存在 · {site["title"]}', render(tpl("404.html"), common), "nav_home")

    write(os.path.join(out, "feed.xml"), rss(site, posts))
    urls = ["/", "/blog/", "/contact/"] + [f'/blog/{p["slug"]}/' for p in posts]
    write(os.path.join(out, "sitemap.xml"),
          '<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">'
          + "".join(f'<url><loc>{site["url"].rstrip("/")}{u}</loc></url>' for u in urls) + "</urlset>\n")
    write(os.path.join(out, "robots.txt"), f'User-agent: *\nAllow: /\nSitemap: {site["url"].rstrip("/")}/sitemap.xml\n')

    if args.base:
        prefix_links(out, "/" + args.base.strip("/"))
    print(f"built {len(posts)} post(s) -> {out}")


if __name__ == "__main__":
    main()
