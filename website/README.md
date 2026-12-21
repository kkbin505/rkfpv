# rkfpv 官网

纯静态网站：Markdown 写博客，一个 Python 脚本生成 HTML，没有 Node、没有框架。
网页设置器（`web/`）不在这里，它照旧发布在 GitHub Pages（`/app/`），官网只链接过去。

```
website/
  site.json        域名、GitHub 地址、联系方式  ← 改联系方式改这里
  i18n.json        页头页脚等界面文字，英文和中文各一份
  posts/en/        英文博客，一篇一个 .md（网址 /blog/...）
  posts/zh/        中文博客（网址 /zh/blog/...）。文件名相同的两篇互为译文，语言切换会直接跳过去
  posts/img/       文章里用的图片，两种语言共用，网址是 /blog/img/...
  templates/       base.html 是公共的页头页脚
  templates/en/    英文页面（默认语言，在网站根目录 /）：index.html 是产品首页
  templates/zh/    中文页面（在 /zh/）
  static/          原样复制到网站根目录：style.css、favicon、图片
  build.py         生成脚本，输出到 dist/
```

## 写一篇博客

在 `posts/en/`（英文）或 `posts/zh/`（中文）里新建 `YYYY-MM-DD-英文短名.md`，例如 `2026-12-20-isp-tuning.md`。文件名里的日期就是发布日期，短名就是网址（`/blog/isp-tuning/`、`/zh/blog/isp-tuning/`）。只写一种语言也可以，那篇就只出现在那种语言的博客里。

```markdown
---
title: SC3336 的 ISP 调参记录
summary: 一两句话，显示在文章列表和搜索结果里。
tags: ISP, 画质
cover: /blog/img/isp-tuning.jpg
---

正文用普通 Markdown：标题、列表、表格、代码块都支持。

![曝光对比](/blog/img/isp-before-after.jpg)
```

- `title` 必填，其余可选。`cover` 不写时，卡片用深灰底加第一个标签当封面。
- 加 `draft: true` 就不会发布；本地 `python3 build.py --drafts` 可以预览草稿。
- 推送到 main 后 Cloudflare 会自动重新生成网站。

## 本地预览

```sh
pip install -r website/requirements.txt
python3 website/build.py
python3 -m http.server -d website/dist 8000     # 打开 http://localhost:8000
```

## 部署到 Cloudflare（Workers 静态资源）

用 Cloudflare Workers 托管 `dist/`，配置在 `wrangler.jsonc`。`worker.js` 只处理 `/api/*`（留言板），其余页面和文件都直接从 `dist/` 出。（Cloudflare 新项目已经不主推 Pages 了，控制台默认就是 Workers。）

Cloudflare 控制台 → Workers & Pages → Create application → Import a repository，选 `kkbin505/rkfpv`，然后填：

| 设置 | 值 |
|---|---|
| Project name | `rkfpv`（要和 `wrangler.jsonc` 的 `name` 一致） |
| Build command | `pip install -r requirements.txt && python3 build.py` |
| Deploy command | `npx wrangler deploy`（默认值） |
| Preview command | 保持默认 |
| Root directory（Advanced settings 里） | `website` |

- 建好后到项目 Settings → Build → Branch control，把生产分支设成放网站的分支（合并前是 PR 分支，合并后是 `main`）。
- 只想在改了网站时才触发构建：Settings → Build → Build watch paths 里只包含 `website/*`。
- 其它分支会上传预览版本，在 Deployments 里能看到预览网址。

## 留言板

`/guestbook/`（`/zh/guestbook/`）匿名留言，存在 Cloudflare D1。新留言先进"待审核"，在 `/guestbook/admin/` 发布、隐藏、删除或回复后才公开。防垃圾：Cloudflare Turnstile 人机验证、隐藏字段、同一访客（IPv4 地址，或 IPv6 的 /64 网段）10 分钟最多 3 条、待审核最多 200 条。被刷屏时，管理页可以一次删掉同一访客的全部待审核留言，或者删掉全部待审核留言。

隐私：不存访客 IP。限流用的是 IP 的哈希，密钥每天随机换一次、两天后删除，所以存下来的哈希连有数据库的人也还原不出 IP；留言审核（发布、隐藏、回复）后哈希也清空。"联系方式"只有管理页能看到。

**先设置，再合并**：`wrangler.jsonc` 里还是占位的 D1 ID、或者 `site.json` 里还是测试用的 Turnstile key 时，正式构建会故意失败（整个网站都不会更新），免得上线一个不能用的留言板。所以下面几步要在合并之前做完。

只需设置一次：

1. 建数据库：Cloudflare 控制台 **Storage & Databases → D1 → Create**，名字 `rkfpv-guestbook`（或 `npx wrangler d1 create rkfpv-guestbook`）。把它的 **Database ID** 填到 `wrangler.jsonc` 的 `database_id`。表由 `worker.js` 第一次用到时自动建。
2. 建 Turnstile：控制台 **Turnstile → Add widget**，域名填 `rkfpv.com`，模式 Managed。把 **Site Key** 填到 `site.json` 的 `guestbook.turnstile_sitekey`（公开的，可以进仓库）。
3. 两个 secret（不进仓库）：Workers & Pages → rkfpv → **Settings → Variables and Secrets**，添加 Secret 类型的
   - `TURNSTILE_SECRET`：Turnstile 的 Secret Key
   - `ADMIN_TOKEN`：管理页密码，至少 16 个字符，用随机生成的（例如 `openssl rand -hex 24`）；太短时管理页和留言接口都不工作

没设 secret 时接口回 503，不收任何留言。

4. （建议）限流规则，防止有人用脚本刷 `/api/*` 把 Workers 免费额度（每天 10 万次请求）用完，那样当天留言板和首页访问量都会失效（网页本身不受影响）：rkfpv.com 的控制台 → **Security → WAF → Rate limiting rules → Create rule**：URI Path 以 `/api/` 开头；同一 IP 10 秒内超过 10 次；动作 Block，持续 10 秒。免费版可以建一条这样的规则。

本地测试：在 `website/` 建 `.dev.vars`（已在 .gitignore 里），写入 Cloudflare 的测试密钥 `TURNSTILE_SECRET=1x0000000000000000000000000000000AA` 和 `ADMIN_TOKEN=` 加至少 16 个字符，然后 `python3 build.py && npx wrangler dev`，打开 http://127.0.0.1:8787/guestbook/ 。

## 首页访问量（Cloudflare Web Analytics）

首页“★ 星标 · ⬇ 下载”后面的“◉ N 次访问（近 30 天）”来自 Cloudflare Web Analytics：`worker.js` 的 `/api/visits` 用 GraphQL Analytics API 查最近 30 天的访问次数（visits），缓存 10 分钟。没配置好时这一项不显示，页面其它部分不受影响。

1. **Web Analytics** 里已经有 rkfpv.com（自动设置）。打开它，地址栏里 `siteTag~in=` 后面的 32 位十六进制就是 **site tag**。
2. **Account ID**：控制台首页右侧，或者地址栏 `dash.cloudflare.com/` 后面那一段。
3. **API 令牌**：右上角头像 → My Profile → API Tokens → Create Token → Create Custom Token：权限 **Account → Account Analytics → Read**，Account Resources 选你的账户。只给读权限。
4. Worker 项目 → Settings → Variables and Secrets → Add，三个都选 **Secret** 类型（从仓库部署会保留 Secret，但会清掉控制台里的普通变量）：
   | 名字 | 值 |
   |---|---|
   | `CF_API_TOKEN` | 第 3 步的令牌 |
   | `CF_ACCOUNT_ID` | 第 2 步的 Account ID |
   | `CF_WA_SITE_TAG` | 第 1 步的 site tag |
5. 打开 `https://rkfpv.com/api/visits` 检查：`{"ok":true,"visits":…}` 就好了；`not_configured` 是少了某个 Secret；`analytics API: …` 是 Cloudflare 返回的错误（令牌权限、ID 不对等）。

令牌不要发给别人，也不要写进仓库；`.dev.vars`（本地测试用）已经在 `.gitignore` 里。

## 域名

正式域名是 **rkfpv.com**（`site.json` 的 `url`，RSS、sitemap、canonical 都用它）。rkfpv.org 跳转过来。两个域名都在 Cloudflare 注册，DNS 也在 Cloudflare。

1. **rkfpv.com**：Worker 项目 → Settings → Domains & Routes → Add → Custom domain，添加 `rkfpv.com`，再添加 `www.rkfpv.com`。Cloudflare 会自动加 DNS 记录和 HTTPS 证书。
2. **www → 根域**：rkfpv.com 的控制台 → 规则 → 重定向规则 → 模板“从 WWW 重定向到根”，状态码 301。
3. **rkfpv.org → rkfpv.com**：rkfpv.org 的控制台 → DNS 里加两条代理（橙色云）记录 `A @ 192.0.2.1` 和 `A www 192.0.2.1`（地址随便填，请求不会到这里）。然后在规则 → 重定向规则里新建：所有传入请求 → 动态 `concat("https://rkfpv.com", http.request.uri.path)`，301，保留查询字符串。

网页设置器仍然在 `https://kkbin505.github.io/rkfpv/app/`，不跟着换域名：板子固件只认这个来源（`files/S99fpv` 的 `WEB_ORIGIN`）。
