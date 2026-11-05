# 编译期工具链（P0）

三个文件构成 A2 预编译链路，**只在导入/构建时运行**，不进 App 运行时：

```
bundle (HTML/CSS/JS)  ──compile_card.mjs──▶  Card IR (纯数据)
   ▲
   └── dump_bundle.py (rslib)
```

## 环境（工作区已具备，无需安装任何依赖）

| 依赖 | 路径 / 版本 | 用途 |
|---|---|---|
| Python + `_rsbridge.pyd` | `anki-desktop/out/pyenv/Scripts/python.exe` + `out/pylib` | 调 `render_existing_card` |
| Node | 22.22.2 | `zlib.zstdDecompressSync`（解新版 colpkg） |
| Playwright | `anki-desktop/node_modules/playwright@1.62.1` | 编译期 headless Chromium |
| Chromium | `~/AppData/Local/ms-playwright/chromium-1234` | 求值 CSS / 执行模板 JS |

`compile_card.mjs` 用 `createRequire(anki-desktop/package.json)` 解析 playwright，
所以脚本可以放在任意目录运行，不必设 `NODE_PATH`。

## 命令

```bash
# 1) rslib → RenderBundle（从真实 colpkg 提取 CSS/字体/JS 资产）
ANKI=/c<USER_HOME>/Desktop/anki
PY="$ANKI/anki-desktop/out/pyenv/Scripts/python.exe"
DOCS="$ANKI/docs/native-card-render"
BUNDLE=/c<USER_HOME>/AppData/Local/Temp/anki-probe-20261105/bundle-JLPT-NEW

"$PY" "$DOCS/compiler/dump_bundle.py" \
  --collection /c<USER_HOME>/AppData/Local/Temp/anki-probe-20261105/collection.anki21b \
  --colpkg "$ANKI/work/import-src/collection-20261105.colpkg" \
  --out "$BUNDLE" \
  --notetype JLPT-NEW \
  --variants light@800x1,dark@800x1

# 2) RenderBundle → Card IR（唯一一处出现浏览器）
node "$DOCS/compiler/compile_card.mjs" \
  --bundle "$BUNDLE" \
  --out "$DOCS/fixtures/JLPT-NEW.card.json" \
  --screenshots

# 3) 校验结构与「无 HTML/CSS/JS 残留」
node "$DOCS/compiler/validate.mjs" "$DOCS/fixtures/JLPT-NEW.card.json"

# 4) 批量编译覆盖集（10 套真实模板，共享媒体目录，字体只解压一次）
node "$DOCS/compiler/batch_compile.mjs" \
  --collection /c<USER_HOME>/AppData/Local/Temp/anki-probe-20261105/collection.anki21b \
  --colpkg "$ANKI/work/import-src/collection-20261105.colpkg" \
  --variants light@800x1,dark@800x1 \
  --out-dir "$DOCS/fixtures"

# 5) 覆盖集总览（校验全部 IR + 语义分布 + 加权覆盖率）
node "$DOCS/compiler/summarize.mjs"
```

`--assets-dir` 可替代 `--colpkg`：直接复制已经解包好的媒体（文件名带 `dec_` 前缀会自动去掉）。
`--card-id` 可指定具体卡片；默认取该笔记类型的第一张。
`--media-dir` 指定共享媒体输出目录（批量脚本自动使用）；`bundle.json` 的 `media_dir` 是相对 bundle 的路径，
编译器用 `path.resolve` 解析。`IR.assets` 只列 `bundle.json.assets` 声明过的文件，共享目录里其它卡的文件不会串进来。

## 产物

| 文件 | 说明 |
|---|---|
| `bundle.json` | 清单：q/a/css 文件名、资产、未解析引用、变体、hash |
| `q.html` / `a.html` | rslib 输出的 HTML fragment（**仅编译期存在**） |
| `style.css` | 笔记类型 CSS（可能含 `@import`、`@font-face`、CSS Nesting） |
| `media/` | 该模板引用的 CSS/字体/JS/图片/音频，已 zstd 解压 |
| `*.card.json` | **Card IR**，运行时唯一输入 |
| `assets/` | 编译期从 DOM 里抽出的内联 SVG（`node-<id>.svg`） |
| `screenshots/` | 编译期 Chromium 截图，供 `QA` 做三方比对 |
| `fixtures/coverage.json` | 批量编译报告：`ok` / `invalid` / `dump_failed` / `compile_failed` / `no_cards` 与各套 warnings |

## 关键实现细节 / 踩过的坑

1. **宿主 DOM 骨架必须复刻**：`setAnkiWebAudio()` 首行是
   `if (!document.getElementById('quiz')) return`。harness 提供
   `<body class="card card1"><div id="quiz"><div id="qa">…</div></div></body>`，
   否则模板 JS 静默空转，编译出来的树和真实复习不一致。
2. **必须在编译期主动调用 hook**：`onUpdateHook` / `onShownHook` 平时由宿主调用；
   不调用会漏掉 JS 生成的节点。
3. **jsdom 不能当编译器**：真实 CSS 含 Nesting、`:has()`、现代伪类，jsdom 直接
   `Could not parse CSS stylesheet` 并丢弃整张样式表。必须用真 Chromium。
4. **zstd**：本机 Python 没有 `zstandard`，`zstd_batch.mjs` 借 Node 22 内置能力批量解压；
   新版 colpkg 的 `media` 清单和每个媒体文件都是 zstd。
5. **`edit:` / `play:` / `morphHighlight:` 不需要复刻 Python 插件 hook**（P0.1 实测更正）。
   该库导出牌组时插件已把语义改写进**模板文本**：渲染后 fragment 里没有 `{{...}}` 残留，
   取而代之是一段 JS（例：`Cloze Jap` 的 `morphHighlight` → `document.querySelectorAll('.field')`
   + `innerHTML.replace(...)`）。编译器正常执行 JS 即可，字段主内容未丢失。
   真正要注意的是插件**运行时动态创建**的 DOM（如 `.ajt__word_info` popup）可能在这张卡上根本不存在，见坑 #13。
6. **变体是运行时参数**：夜间模式、`@media` 断点、字号缩放不能只编译一份快照。
   variant key 格式 `{light|dark}@{width}x{scale}`；v1 用 Taffy 动态布局后可取消预生成。
7. **CSS 求值后仍可能残留 `var()` / `calc()` / `url()`**，编译器会删掉这些属性并记
   `warnings`，`validate.mjs` 再把整份 IR 扫一遍，确保运行时不需要 CSS 引擎。
8. **内联 SVG 必须外提**：IR 里不允许出现任何 HTML 片段，编译期把 `<svg>` 的
   `outerHTML` 写成 `assets/node-<id>.svg`，节点只留 `src`。
9. **`[sound:xxx.mp3]` / `[anki:tts...]` 是宿主标记，不是 HTML**（实测最易漏的一条）。
   Chromium 会把它们当正文显示，音频能力就整个丢了 —— 而实测库里 98.2% 的笔记带音频。
   `expandHostMarkers()` 在生成 harness 时把它们替换成 `data-ir-audio` 的 `audio` 节点，
   序列化时转成 `play-audio` 行为并去重写入 `behaviors`。修复后 JLPT-NEW 的
   question 1 个、answer 4 个音频节点，3 个不同 mp3，卡片高度从 556px 变为 489px
   （长文件名文本被按钮取代，与真实 Anki 一致）。
   注意：藏在隐藏容器里的音频节点 `rect` 会是 `0x0`（实测 answer 侧 id=31），渲染器要跳过但仍须保留行为。

## 边界

- 不写 `collection.anki21b`，不改 apkg / 同步协议 / `rslib`。
- `dump_bundle.py` 会**复制**一份 collection 再打开，避免 rslib 写 WAL 污染原始库。
- headless Chromium 无界面；不启动任何 GUI 应用。

## 宿主标记与行为对照（P0.1）

| 渲染后标记 / 写法 | 编译期产物 | 运行时职责 |
|---|---|---|
| `[sound:x.mp3]` / `[anki:tts...]` | `audio` 节点 + `play-audio` | 原生播放器；`0x0` 节点跳过绘制但保留行为 |
| 上述标记位于 `#autoplay` / `.autoplay` 内 | `trigger:auto` / `on:load` | 显示该面即自动播放 |
| `[[type:cloze:Clone]]` | `input` 节点 + `check-answer` | 原生输入框 + 答案比对 |
| `onclick="feedback()"` 等 6 种 | `host-command`（`feedback` / `lookup` / `toggle-furigana` / `show-left` / `show-right` / `play-video`） | 以 signal/回调交给宿主，不自己实现 |
| CSS 含悬停规则 | 触发元素加 `show-panel` + `trigger:tap`；`frame.hover_deltas[group][nodeId]` 存样式差值 | Android 点击时套用差值 |
| `anki.imageOcclusion.setup()` | `unsupported` → 校验失败 → 回落 WebView | 遮挡由宿主 canvas 画，编译期无 DOM 可冻结 |

## 已知限制（P0.1）

- **CSSOM 的坑**：Chromium 给**每个** `CSSStyleRule` 都挂了 `cssRules`（多数为空列表）。
  判断「这是容器规则」必须用 `r.cssRules.length`，否则所有普通规则都会被递归跳过，
  `selectorText` 永远读不到。`@import` 的规则在 `CSSImportRule.styleSheet` 里，不在 `cssRules`；
  CSS Nesting 的 `&:hover` 要用父选择器展开。
- hover 弹层的触发元素由插件 JS 动态生成，本库 9 张样本卡都没有实例：
  `JLPT-NEW.hover_rule_count=3`、`hover_trigger_count=0`，warnings 会明确写出这个区分。
  纯 `::after` / `::before` 伪元素内容不在 DOM 树里，v0 冻结不了。
- `_yumin.woff2` / `_kso.woff2` / `_yumindb.woff2` 需要构建期转成 otf/ttf；本机无
  `fontTools` / `brotli` / `wawoff2`，按约定不擅自安装，编译器只输出 warning。
- `Image Occlusion` notetype 在本库 0 张卡片，批量报告标 `no_cards` 而非失败。

## 坑 #10~#14（P0.1 新增）

10. **`[[type:...]]` 也是宿主标记**：`{{type:...}}` 经 rslib 渲染后是 `[[type:cloze:Clone]]`，
    Chromium 会把它当正文。`expandHostMarkers()` 现在转成 `data-ir-type` 的 `input` 节点
    （`Cloze_Jap` 每面每变体 1 个），`validate.mjs` 会把残留判为 purity 违规。
11. **inline handler 不是 DOM toggle**：全库只有 6 种（`feedback()` / `lookUp()` /
    `toggle_jp1k_furigana()` / `LeftDisplay()` / `RightDisplay()` / `playVideo()`），全是宿主命令。
    旧版把它们塞进 `toggle` + `target=<handler 摘要>` 是语义错误，现在精确映射为 `host-command`。
12. **`#autoplay` 容器**：模板 JS 会 `elem.click()` 自动播放音频。编译期用
    `el.closest('#autoplay, .autoplay')` 识别，冻结成 `trigger:auto`，否则复习时音频不响。
13. **hover 规则藏在 `@import` 子表 + CSS Nesting 里**：见上「CSSOM 的坑」。
    另外触发元素常由插件 JS 动态生成，卡片 DOM 里没有实例时不能假装有 `hover_deltas`。
14. **共享媒体目录**：批量编译若不共享，55 MB 字体会被每套模板重复解压 10 次；
    同时 `collectAssets` 必须只按 `bundle.json.assets` 取文件，否则共享目录里其它卡的音频会串进本卡 IR。
