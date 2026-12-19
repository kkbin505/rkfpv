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
- 推送到 main 后 Cloudflare Pages 会自动重新生成网站。

## 本地预览

```sh
pip install -r website/requirements.txt
python3 website/build.py
python3 -m http.server -d website/dist 8000     # 打开 http://localhost:8000
```

## 部署到 Cloudflare Pages

Cloudflare 控制台 → Workers & Pages → 创建 → Pages → 连接到 Git，选 `kkbin505/rkfpv`，然后填：

| 设置 | 值 |
|---|---|
| 生产分支 | `main` |
| 框架预设 | 无 |
| 构建命令 | `pip install -r requirements.txt && python3 build.py` |
| 构建输出目录 | `dist` |
| 根目录（高级） | `website` |
| 环境变量（可选） | `PYTHON_VERSION` = `3.12` |

- 只想在改了网站时才触发构建：项目设置 → 构建 → “构建监视路径”里只包含 `website/*`。
- 其它分支和 PR 会自动生成预览网址，合并前可以先看效果。

## 域名

正式域名是 **rkfpv.com**（`site.json` 的 `url`，RSS、sitemap、canonical 都用它）。rkfpv.org 跳转过来。两个域名都在 Cloudflare 注册，DNS 也在 Cloudflare。

1. **rkfpv.com**：Pages 项目 → 自定义域 → 添加 `rkfpv.com`，再添加 `www.rkfpv.com`。Cloudflare 会自动加 DNS 记录和 HTTPS 证书。
2. **www → 根域**：rkfpv.com 的控制台 → 规则 → 重定向规则 → 模板“从 WWW 重定向到根”，状态码 301。
3. **rkfpv.org → rkfpv.com**：rkfpv.org 的控制台 → DNS 里加两条代理（橙色云）记录 `A @ 192.0.2.1` 和 `A www 192.0.2.1`（地址随便填，请求不会到这里）。然后在规则 → 重定向规则里新建：所有传入请求 → 动态 `concat("https://rkfpv.com", http.request.uri.path)`，301，保留查询字符串。

网页设置器仍然在 `https://kkbin505.github.io/rkfpv/app/`，不跟着换域名：板子固件只认这个来源（`files/S99fpv` 的 `WEB_ORIGIN`）。
