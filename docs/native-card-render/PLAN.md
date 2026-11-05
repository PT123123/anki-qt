# 原生卡片渲染（Native Card Render）实施计划

> 状态：**P0 / P0.1 / P1 / P3 / P4 / DOC 已完成并跑通**，P2（Android 渲染器）与 P5（Taffy 布局内核）待认领。
> 创建于 2026-11-05，同日第二轮更新（实测见 §11），第三轮更新（P1/P3/P4 实测见 §12）。
> 本目录现位于 **`anki-qt/docs/native-card-render/`**，随 `anki-qt` 仓库提交（原先在工作区根 `docs/` 中立区）。
> 任务分派见 [TASKS.md](TASKS.md)，IR 协议见 [schema/card_ir.schema.json](schema/card_ir.schema.json)。

---

## 0. 决议

采用 **A2 离线预编译** 路线：

- **运行时（复习界面）零 HTML / CSS / DOM / JS / WebView**。App 只读一份结构化数据 `Card IR`，用原生视图树画出来。
- **编译期（导入牌组时 / 构建机上）用一次 headless Chromium** 把模板 JS 跑完、把 CSS 求值成具体属性、把布局量出来，输出 IR 存库分发。这一步用的不是新框架，是把浏览器当**编译器**用：编译器很重，但产物里不带编译器。
- **不引入统一跨平台 UI 框架**。IR 是运行时才知道节点数的动态树，Slint / NSH / Qt for Android / Flutter 这类「编译期固定组件结构」的声明式框架不匹配；且会往 APK 里塞新运行时。
- **显示层 = 共享布局内核 + 两端薄绘制**：Windows 用现有 Qt6 Widgets + `QPainter`，Android 用现有 Compose。v0 连布局引擎都不需要（IR 带编译期 bounds 快照），v1 再引入 Rust/Taffy 做动态布局。

### 与既有硬约束的冲突

下列三份文档把「卡片必须 WebView 级渲染」写成了硬约束，与本决议直接冲突：

- `docs/anki-qt/DECISION-2026-11.md` §4
- `docs/desktop-rewrite/PLAN.md` §2.2 / C4
- `anki-droid/anki-android/docs/development/fork-ui-stack-boundary.md`

**本文件为新的决议记录**：上述条款在 P4 正式接管复习流程之前必须完成修订（任务 `DOC`）。
修订完成前，**不得改动现有复习流程的任何逻辑** —— P0~P3 全部是旁路新增能力，可随时丢弃。

---

## 1. 支撑这个决议的实测数据

数据源：`work/import-src/collection-20261105.colpkg`（830 MB 真实牌组备份）。
包格式：新版 `meta` 为 protobuf，`collection.anki21b` / `media` / 每个媒体文件均为 **zstd**；
新 schema 的 `notetypes/templates/fields.config` 也是 protobuf（模板正文在 field 1/2，CSS 在 field 3）。

| 维度 | 实测 |
|---|---|
| 规模 | 25,046 笔记 / 29,639 卡片 / 34 笔记类型 / 46 套模板 / 40,059 媒体文件 |
| 媒体 | 32,170 mp3、5,637 jpg、1,456 webp、333 svg、248 png + otf/ttf/woff2 字体 + 被 `@import` 的 CSS + 1 个插件配置 JS |
| 字段内容 | 平均 265 字符；98.2% 带 `[sound:]`，27.7% 带 `<img>`，7.1% 带 inline style；**几乎无 script/canvas/iframe/MathJax** |
| 主力牌组 | `JLPT-NEW` 独占 12,810 笔记（51%），模板 23,401 字符 + CSS 7,968 字符 |
| CSS 全库 | 54,398 字节 / 516 规则 / **134 种属性 / 375 个选择器**；含 `:has()`、`:nth-child(3n+1)`、`@media`、18 个 `@font-face`、CSS Nesting |
| JS 全库 | 11/34 模板含脚本，全是 `querySelector` / `classList` / `addEventListener` / `pycmd` 类 DOM 变换与事件绑定；**无 fetch / setTimeout / localStorage / MathJax** |
| 渲染产物 | `render_existing_card` 只给 HTML fragment 文本 + 单独 CSS，不解析 DOM、不执行 JS；JLPT-NEW 正面去掉 3 段 script 后仅 17 个元素、13 种标签、0 个 inline style |
| 编译期求值 | jsdom 执行模板 JS 后 DOM 只 **+2 个 `<em>`、+2 个 `lang`、删若干空格**，变换完全确定；但 jsdom 对真实 CSS 直接报 `Could not parse CSS stylesheet`（Nesting / 现代伪类）→ **编译期必须用真 Chromium** |

结论：复杂度集中在 34 套模板，不在 25k 条笔记内容里；因此工作量是「实现一次编译器」，不是「清洗数据」或「实现浏览器运行时」。

---

## 2. 架构

```
  apkg / colpkg
      │  dump_bundle.py  (rslib render_existing_card，读 protobuf + zstd)
      ▼
  RenderBundle { q.html, a.html, style.css, media/, bundle.json }
      │  compile_card.mjs  (Playwright headless Chromium，仅此一处有浏览器)
      │    · 复刻宿主 DOM 骨架 #quiz / #qa / .card.card1
      │    · 注入宿主 API stub，执行模板 JS + onShownHook/onUpdateHook
      │    · 求值 CSS → computed style，量 getBoundingClientRect
      ▼
  Card IR (JSON，唯一真源)  ── 随库分发 / sidecar 落盘
      ├── Windows: anki-qt  QPainter / QWidget  (+ Qt6::Svg)
      └── Android: Compose  (CardViewerFragment 新屏)
```

**IR 必须是唯一真源**：两个平台不再各自解释 HTML，只各自把同一棵树画出来。
DOM/CSS 之所以「能替代」，是因为它们在编译期就被求值成属性，运行时没有「解释」这一层。

### 分层边界

| 层 | 职责 | 不负责 |
|---|---|---|
| 编译器（Node/TS） | 跑一次浏览器、求值、导出 IR | 运行时任何事 |
| IR | 纯数据：视图树 + 求值后属性 + bounds + 行为原语 + 资源清单 | 不含 HTML/CSS/JS/选择器 |
| 布局内核 v1（Rust/Taffy） | Block/Flex/Grid 计算，文本与图片测量回调交回平台 | 不绘制、不读字体 |
| 平台绘制层 | 把 IR 画成像素 | 不改 IR 语义 |
| 行为运行时 | 音频、cloze 揭示、点击/hover 原语、主题与缩放选变体 | 不执行任意脚本 |

---

## 3. IR v0 协议要点

完整 schema：`schema/card_ir.schema.json`（JSON Schema draft-07）。

- **变体矩阵**：`{theme}@{width}x{scale}`，如 `light@800x1`、`dark@360x1.25`。
  夜间模式 `--canvas`/`--fg`、`@media(475px/1024px)`、字号缩放都是运行时参数，IR 不存单份快照，按变体预生成。
- **节点**：`text` / `box` / `image` / `svg` / `ruby` / `audio` / `cloze` / `break`。
  `style` 里是**求值后的具体值**（`rgb(...)`, `px`, 已展开的 `var()` / `calc()`），没有选择器、没有层叠、没有继承待决。
  `rect` 是编译期 Chromium 量出的 bounds（相对卡片内容区），文本节点额外带 `runs`（逐段文本 + bbox），供 ruby / bidi 精确绘制。
- **行为原语**：`play-audio` / `reveal-cloze` / `toggle` / `show-panel` / `open-link` / `replay-audio`，不存 JS 源码。
- **资源**：逻辑名 + sha256 + kind + bytes，实体在 sidecar `card_ir/assets/`。
- **可追溯**：`source` 记录模板/CSS 的 sha256、编译器版本、Chromium 版本、编译时间；`trace` 记录模板 JS 调用过的宿主 API，供行为运行时对齐。

**v0 用 bounds 快照，不引入布局引擎**（快速跑通、便于和编译期截图做像素比对）；
**v1 引入 Taffy 动态布局**，把 `rect` 降级为「校验参考值」，支持任意宽度/字号而无需预生成所有变体。

### 已知必须自己实现、框架帮不上忙的部分

`ruby`/`rt` 注音定位、pitch accent SVG、bidi/RTL、6 个自定义字体（压缩后约 50 MB，含 woff2 → 编译期转 otf/ttf）。
连 Skia 的 SkParagraph 都不原生支持 ruby，只能手工定位两段 TextBlob。这部分是真正的工作量，与框架选型无关。

---

## 4. 阶段路线

| 阶段 | 内容 | 状态 | 任务 |
|---|---|---|---|
| **P0** | IR schema + 编译器原型 + 真实牌组跑通并产出 fixture | **完成** | `IR`（本 agent） |
| **P0.1** | 10 套真实模板批量编译覆盖集（9 套成功 / 92.7% 笔记）+ 宿主语义补齐 | **完成** | `BATCH` / `IR2`（本 agent） |
| P1 | Windows 原生渲染器：`IRCardWidget`（QPainter），不改现有复习流程 | **完成**（9 套 × 双面双变体 36 张截图全 PASS） | `WIN`（本 agent） |
| P2 | Android 原生渲染器：Compose `CardIrView`，只挂新屏 | 待认领 | `AND` |
| P3 | 快照比对测试：编译期 Chromium 截图 vs WIN vs AND 三方比对 | **完成**（WIN 侧区域化容差 + 墨迹结构检查） | `QA`（本 agent） |
| P4 | 存储/导入接入：IR sidecar 落盘与同步、`AnkiPackageImporterFragment` 触发预编译 | **完成**（sidecar 存储 + 失效 + 回落契约；导入触发点待 P2） | `STO`（本 agent） |
| P5 | 布局内核 Taffy + FFI，替换 bounds 快照 | **内核完成**（块级复现 ≤4.5px；行内需 IR v1.1） | `LAY`（本 agent） |
| 贯穿 | 三份硬约束文档修订 + 决议归档 | **完成** | `DOC`（本 agent） |

P1/P2/P3 可以完全并行（都只依赖 P0 的 schema 与 fixture）。P4 依赖 P1/P2 至少一个渲染器可用；P5 依赖 P3 有稳定比对基线。

---

## 5. 存储与同步边界（硬约束）

来自根 `AGENTS.md`：**不得从本项目修改 `rslib/`、`pylib/anki`、DB schema、同步协议或 apkg 格式**。
`anki-qt/backend` 对 rslib 只能走 path dependency；`anki-desktop/` 里有另一个 agent 未提交的 PyQt6 工作，不要 stage/commit。

因此 IR **不进 `collection.anki21b`、不改 apkg、不改同步协议**：

- IR 作为 sidecar 存于 collection 同目录 `card_ir/<card_id>.json`（或按模板 hash 分片的 pack 文件），资源在 `card_ir/assets/`。
- 模板/CSS 变更 → `source` 里的 hash 失配 → 标记该卡 `stale`，触发重编译。
- 同步只传 IR 文件（可选，按 `sha256` 去重），不同步 HTML。
- 缺 IR / IR 损坏 / 版本不兼容 → **回落到现有 WebView 复习流程**，绝不阻断用户复习。

---

## 6. 兼容性降级策略

| 情况 | 处理 |
|---|---|
| IR 缺失 / stale / 版本不兼容 | 回落 WebView 现有流程（P4 之前这本来就是常态） |
| 模板含无法冻结的 JS 意图（fetch / setInterval / WebSocket / MathJax / eval / storage） | 编译期标记 `unsupported`，该模板不产出 IR，回落 WebView（`setTimeout` 除外：编译期同步执行以捕获确定性 DOM 变更） |
| 运行时参数未命中预生成变体 | 选最接近变体 + IR v1 的 Taffy 重排；v0 阶段按比例缩放 bounds |
| `:hover` 音调/提示弹层 | 编译期扫描 `@import` + CSS Nesting 里的悬停规则，改写为 `tap` 触发的 `show-panel`，并把悬停前后 computed style 差值存进 `frame.hover_deltas`；本库样本卡的触发元素由插件 JS 动态生成（无实例），见 §11 |
| 插件过滤器（`edit:` / `play:` / `morphHighlight:`） | **实测更正**：该库导出牌组时插件语义已烘进模板文本，rslib 渲染产物里是一段 JS，编译期执行即可覆盖，**不需要复刻 Python addon hook**（见 §11） |
| `anki.imageOcclusion.setup()` | 遮挡矩形由宿主运行时画 canvas，编译期无 DOM 可冻结 → `host_stubs` 标 `unsupported`，该模板回落 WebView，绝不静默产出无遮挡卡片 |

---

## 7. 验收标准

1. `compiler/compile_card.mjs` 能把真实 `JLPT-NEW` 卡编译成通过 schema 校验的 IR（**已达成**，实测见 §10）。
2. IR 里不含任何 `<script` / `url(` / `var(` / 选择器文本（自动检查，见 `compiler/validate.mjs`，**已达成**：`ok=true, errors=[], node_count=196`）。
3. `[sound:]` / `[anki:tts]` 必须转成 `audio` 节点与 `play-audio` 行为，正文不得残留方括号标记（**已达成**，见 §10）。
4. Windows / Android 渲染器对 `fixtures/JLPT-NEW.card.json` 的输出，与编译期 Chromium 截图在容差内一致（`QA`）。
5. IR 渲染路径上不创建任何 WebView / WebEngine 实例（用进程与依赖检查验证）。
6. 全程不触碰 `anki21b` schema、apkg 格式、同步协议。

---

## 8. 明确不做

- 不用 Slint / NSH / Qt for Android / Flutter 重写外壳，也不把它们绑到卡片渲染上（可继续用于设置页等静态界面）。
- 不选 Ultralight（无 Android）、不用 jsdom 当编译器（吃不了真实 CSS）。
- 不因为「APK 包体」剥 WebView：Android 系统 WebView 是系统组件，APK 内 Chromium 增量为 0；真正省的是运行时进程、内存、启动延迟与碎片化。
- 不为了「验证」启动 GUI 应用；headless Chromium 无界面，属编译工具。
- 不主动 push / 开 PR / 装新命令行工具。

---

## 9. 本轮交付清单

| 文件 | 内容 |
|---|---|
| `PLAN.md` | 本计划 |
| `TASKS.md` | 给其他 agent 的任务卡与接口契约 |
| `schema/card_ir.schema.json` | IR v0 JSON Schema |
| `compiler/dump_bundle.py` | rslib → RenderBundle（含 zstd / protobuf / 媒体提取） |
| `compiler/compile_card.mjs` | RenderBundle → Card IR（Playwright headless） |
| `compiler/host_stubs.js` | 编译期宿主 API 复刻 |
| `compiler/validate.mjs` | IR 校验 + 「无 HTML/CSS/JS 残留」检查 |
| `compiler/README.md` | 运行方式与环境要求 |
| `fixtures/JLPT-NEW.card.json` | 真实牌组编译产物 |
| `compiler/batch_compile.mjs` | 批量编译覆盖集；共享媒体目录使 55 MB 字体只解压一次 |
| `compiler/summarize.mjs` | 覆盖集校验、IR 语义分布、按笔记加权覆盖率 |
| `fixtures/*.card.json`（9 套） | 真实模板 IR，双面 × `light@800x1`/`dark@800x1` |
| `fixtures/coverage.json` | 批量报告（成功/失败/`no_cards`/warnings/unsupported） |
| `fixtures/screenshots/<slug>/*.png` | 编译期 Chromium 参考图 + 原生渲染图（QA 基线，72 张） |
| `fixtures/assets/svg-*.svg` | 提升到 sidecar 的内联 SVG（内容寻址） |
| `compiler/workspace.mjs` | 工作区根定位（向上找 `anki-desktop/package.json`），替换硬编码相对路径 |
| `compiler/font_probe_cdp.mjs` | 独立 CDP 字体探测（注意：其简易服务器不挂 CSS，结论不可用作最终依据） |
| `compiler/zstd_batch.mjs` | 共享媒体目录的批量 zstd 解压 |

### Windows 侧交付（`anki-qt/`，P1/P3/P4）

| 文件 | 内容 |
|---|---|
| `src/ir_card.{h,cpp}` | Card IR 读取与求值（节点树、样式继承、变体选择） |
| `src/ir_card_widget.{h,cpp}` | `QPainter` 原生渲染器（box/text/image/svg/ruby/audio/cloze/input） |
| `src/card_ir_store.{h,cpp}` | sidecar 存储：原子替换、损坏检测、stale 判定、内容寻址资产 |
| `tests/tst_ir_card.cpp` | 渲染器门禁（离屏，7 用例） |
| `tests/tst_card_ir_store.cpp` | 存储门禁（离屏，13 用例） |
| `tests/data/card-ir/*.card.json` | 渲染器门禁用的 IR fixture |
| `tools/ir_card_shots.cpp` | 把每个 fixture 面/变体渲染成 PNG，供 QA 比对 |
| `tools/ir_card_compare.cpp` | QA 门禁：区域化容差 + 墨迹结构检查 |
| `tools/font_probe.cpp` | Qt 字体回退与 `addApplicationFont` 真实 family 名诊断 |
| `docs/anki-qt/CARD-IR.md` | 渲染器分层、代码位置、字体与 offscreen 陷阱、行为原语表 |
| `docs/anki-qt/DECISION-2026-11.md` §6 | 「Card IR 取代 WebView 运行时」决议记录 |

环境（已核实）：`anki-desktop/node_modules/playwright@1.62.1` + `ms-playwright/chromium-1234`，
`anki-desktop/out/pyenv/Scripts/python.exe` + `out/pylib/anki/_rsbridge.pyd`，Node 22 内置 `zlib.zstdDecompressSync`。
**无需安装任何依赖。**

---

## 10. P0 实测结果（2026-11-05）

命令链：`dump_bundle.py`（830 MB colpkg → RenderBundle，13 个资产、0 个未解析引用）
→ `compile_card.mjs`（Playwright headless）→ `validate.mjs`。

| 项 | 结果 |
|---|---|
| 输入 | 真实卡 `card_id=1706102393680`，笔记类型 `JLPT-NEW`（占全库 51% 笔记） |
| fragment | question 14,137 B / answer 21,021 B / CSS 7,968 B |
| 资产 | 13 个：9 个字体（约 55 MB otf/ttf/woff2）、1 个 `@import` CSS、1 个插件配置 JS、3 个 mp3 |
| IR | 591,772 B，`light@800x1` + `dark@800x1` 两个变体 |
| 节点 | question 30 / answer 68（合计 196 个节点、4 个变体帧） |
| 模板 JS 生效证据 | 出现 2~3 个 `<em>`、5~9 个 `lang` 属性，与离线 AOT 实验「+2 `<em>`、+2 `lang`」吻合 |
| 变体生效证据 | light↔dark 有 66（question）/ 204（answer）处求值后样式差异，主要是前景色 `rgb(31,41,55)` → `rgb(229,231,235)` |
| 音频 | question 1 / answer 4 个 `audio` 节点，3 条去重 `play-audio` 行为；正文 `[sound:]` 残留 0 |
| 注音 | answer 侧识别出 `ruby`/`rb`/`rt` 三种节点 |
| 校验 | `validate.mjs`：`ok=true, errors=[], warnings=[], node_count=196`；`unsupported=[]` |
| 截图 | 4 张编译期 Chromium 全页 PNG（双面 × 双变体），供 `QA` 做三方比对 |

**P0 暴露并已修复的缺口**：`[sound:]` 是宿主标记而非 HTML，直接编译会把它当正文、丢失音频。
修复方式见 `compiler/README.md` 坑 #9。

**P0 时的待办已在 P0.1 处理或更正**：插件过滤器不需要复刻（实测，见 §11）；
`:hover` → tap、`[[type:]]`、inline handler、自动播放语义已进编译器（见 §11）。
仍留给后续任务：`ruby` 精确字形定位、pitch SVG、woff2 → otf/ttf 转换由平台渲染器负责；Taffy 动态布局（v1）。

## 11. P0.1 实测结果（2026-11-05，同日第二轮）

命令：`node compiler/batch_compile.mjs --collection <collection.anki21b> --colpkg <...colpkg> --variants light@800x1,dark@800x1`。
**34 秒完成**：所有 bundle 共享 `shared-media/`，55 MB 自定义字体只 zstd 解压一次；`IR.assets` 只列
`bundle.json` 声明过的资产，共享目录里其它卡的文件不会串进本卡 IR。

| 项 | 结果 |
|---|---|
| 覆盖集 | 10 套真实笔记类型；**9 套编译成功、0 校验错误、0 unsupported** |
| 加权覆盖 | 23,225 / 25,046 笔记 = **92.7%**（主力 6 套占 89%，另含 Basic / Basic-ae247 / Cloze_Jap 验证结构差异） |
| 产物 | 9 份 `*.card.json` 合计 1,827 KB，每份双面双变体；`summarize.mjs`：`all_valid=true` |
| 唯一未覆盖 | `Image Occlusion`：库里只有 notetype 定义、**0 张卡片**，报告标 `no_cards`（非编译失败）。其模板靠 `anki.imageOcclusion.setup()` 运行时画 canvas，已加入 `unsupported` 回落 |
| 新增宿主语义 | `input` 节点（`[[type:cloze:Clone]]` → 原生输入框 + `check-answer`）、`host-command`（`feedback / lookup / toggle-furigana / show-left / show-right / play-video` 6 种 inline handler 精确映射）、`trigger:auto`（`#autoplay` 容器内音频）、hover→tap 扫描 + `hover_deltas` |
| 校验增强 | purity 新增 `[[type:` / `[sound:` / `[anki:tts` 残留检测；`unsupported` 非空一律判失败并回落 |

**实测推翻的旧假设**：`edit:` / `play:` / `morphHighlight:` 不是编译期需要复刻的 Python 插件 hook。
34 套模板里非标准过滤器共 18 处，渲染后 fragment 中已无 `{{...}}` 残留 —— 插件在导出牌组时把语义改写进模板 JS
（例：`Cloze Jap` 的 `{{morphHighlight:furigana:Expression}}` 变成一段 `document.querySelectorAll('.field')` + `innerHTML.replace(...)`）。
编译器正常执行这段 JS 即可，字段主内容也未丢失。**不需要改动 `pylib/anki` 或 `rslib`**，这与根 `AGENTS.md` 的硬约束一致。

**仍属遗留（IR v1 / 平台侧）**：

1. hover 弹层的触发元素（`.ajt__word_info` / `.ajt__tooltip`）是插件 JS 动态生成的，本库这 9 张样本卡的 DOM 里都没有实例：
   `JLPT-NEW` 单帧扫到 3 条悬停规则但 `hover_trigger_count=0`，warnings 明确区分「有规则」与「无实例」
   （`summarize.mjs` 的 `css_rules` 是 4 个变体帧累加，故 JLPT-NEW 显示 12）。
   遇到确实生成了这些元素的卡片，编译器会自动产出 `show-panel` + `hover_deltas`；
   **纯 `::after` / `::before` 伪元素内容不在 DOM 树里，v0 无法冻结**，需 v1 单独处理。
2. `_yumin.woff2` / `_kso.woff2` / `_yumindb.woff2` 三个字体：本机无 `fontTools` / `brotli` / `wawoff2`，
   按约定不擅自安装工具。编译器现在对每个 IR 输出 warning；`WIN`（QFontDatabase）/ `AND`（Typeface）
   需构建期转换或改用 otf/ttf 回退。
3. `Cloze Jap` 有 3 个字体引用在包里不存在（`_OpenSans-Light.ttf` / `_TakaoPMincho.ttf` / `_yumin.ttf`），
   编译期字体回退与真实 Anki 可能有细微差异，已记入 warnings。
4. 图片遮挡的编译期语义未实现（`anki.imageOcclusion.setup()` → `unsupported` → 回落 WebView）。

---

## 12. P1 / P3 / P4 实测结果（2026-11-05，第三轮）

### 12.1 P1 · Windows 原生渲染器（`WIN`）

交付 `src/ir_card.{h,cpp}` + `src/ir_card_widget.{h,cpp}`，独立静态库 `anki_ir`，
**故意不链 `anki_core`**（保证这条路径上不可能创建 WebView2 实例）。
唯一的 Qt 新增依赖是 `Qt6::Svg`（pitch accent / 播放按钮矢量）。

**渲染能力**：`box`（背景/逐边 border/圆角）、`text`（富文本 run + 样式继承）、
`image`、`svg`、`ruby`（`rt` 居中手工定位）、`audio`（含 Anki 真实播放按钮 SVG）、
`cloze`（揭示态切换）、`input`、`break`。

**实测结论**：9 套真实模板 × 双面 × 双变体 = **36 张卡片截图全部 PASS，`ir_card_compare` exit=0**。
- 画布尺寸与编译期 Chromium **完全一致**（如 800×489 / 800×587）。
- `Basic` 模板的 ASCII 文本**像素级完全相同**（soft=0、hard=0）。
- CJK 残差来自 Skia 与 Qt 的栅格化/合成粗体差异，不是布局错误 —— 故 P3 用区域化容差区分。

**踩过的坑（都是「照着做会再踩一遍」的那种）**：

1. **Qt offscreen 平台插件不提供任何系统字体**：`QFontDatabase::families()` 返回 0，
   渲染全部变成豆腐块且**不报错**。headless 跑必须设 `QT_QPA_FONTDIR=C:/Windows/Fonts`，
   CMake 里已固化为 `ANKI_SYSTEM_FONT_DIR` 并注入 ctest 环境。
2. **`QFont::setFamilies` 的回退链被自己过滤掉了**：原实现按 `installed.contains()` 过滤，
   而 offscreen 下字体库为空 → emoji/符号回退链被整条丢弃。
   修复为**无条件追加** `Segoe UI Emoji / Segoe UI Symbol / Microsoft YaHei / Arial / sans-serif`。
   实测 `[Source Han Serif JP, Segoe UI Emoji]` 下 U+1F50D 的 advance/ink 与纯 Segoe UI Emoji 一致，
   逐字符回退成立。
3. **CSS 空白折叠**：Chromium 对行首换行 + 缩进给**零宽 rect**，IR 若照抄原文，
   原生端会把文字画到错误位置（实测墨迹 428 vs 55）。
   编译器 `runsOf` 必须剔除零宽字符。
4. **`@font-face` 的别名 ≠ 字体真实 family**：CSS 写 `Source Han Serif JP`，
   字体文件真实名是 `Source Han Serif JP Medium`；Qt `addApplicationFont` 注册后 family 才是前者。
   编译期用 CDP `CSS.getPlatformFontsForNode` 问 Chromium 实际用的平台字体面，才拿到
   `Source Han Serif JP Medium`（`@font-face` status=loaded）。
5. **音频播放按钮不是「画一个圆圈」**：模板 CSS 依赖
   `<a class="replay-button soundLink"><svg class="playImage">…</svg></a>` 这套真实标记，
   编译器产空 `<span>` 时 Chromium 参考图里按钮直接消失。
   已改为产 Anki 真实标记（`anki-desktop/qt/aqt/sound.py` 为准），
   且 hoist 成独立 SVG 后颜色丢失 → **烘焙 computed fill / stroke / stroke-width**。
   原生端若 audio 节点已有 svg 子节点则不再自造 ▶。

### 12.2 P3 · 三方比对（`QA`）

`tools/ir_card_compare.cpp`（原生侧）+ `tools/ir_card_shots.cpp`（出图）：

- **区域化**：逐像素建 region map（Background → Box → Image/Widget → Text runs），
  每区独立预算，避免「文字抗锯齿噪声」掩盖「卡片背景画错」：

  | 区域 | 软差异占比上限 | 硬差异像素上限 |
  |---|---|---|
  | Background | 0.004 | 40 |
  | Box | 0.02 | 400 |
  | Text | 0.45 | 6000 |
  | Image | 0.02 | 400 |
  | Widget | 0.05 | 200 |

  软差异 = delta > 24，硬差异 = delta > 96；软差异只报告，硬差异按预算判定。
- **结构检查**：除像素外，再比较**墨迹计数 + 墨迹包围盒**（以矩形内众数色为背景，
  delta > 40 记为墨迹），阈值 `ratio > 0.70 || delta > 30.0` 判失败 —— 抓「字画在别处」这类
  像素预算抓不到的错。
- 无参考图 → 标 SKIP，不计失败。

### 12.3 P4 · IR 落盘（`STO`）

`src/card_ir_store.{h,cpp}`：**IR 不进 `collection.anki21b`**，存 sidecar
`<collection dir>/card_ir/cards/<card_id>.json` + `card_ir/assets/<sha256>`。

- 写入用 `QSaveFile`（临时文件 + rename，**原子替换**），写前校验 JSON 与 `ir_version`。
- 读失败**返回错误而不是抛异常**，损坏即视为「没有 IR」。
- `isStale` 比对 `source.template_sha256` / `css_sha256`。
- 资产**内容寻址**（sha256），同资源只存一份。
- 回落契约：缺 IR / 损坏 / 版本不兼容 → 回落到现有 WebView 复习流程，绝不阻断复习。

门禁 `tst_card_ir_store` **13 用例全绿**（原子替换、损坏检测、stale 检测、资产去重、
体积统计、临时文件清理、sidecar 不污染 collection）。

### 12.4 DOC · 硬约束文档修订

- `docs/anki-qt/DECISION-2026-11.md`：§4 底线保留（不碰 `rslib`/`pylib`/DB schema/同步协议），
  实现路径改写；新增 §6「卡片渲染：Card IR 取代 WebView 运行时」。
- `docs/desktop-rewrite/PLAN.md` §2.2 / C4：按同一决议修订。
- `anki-droid/anki-android/docs/development/fork-ui-stack-boundary.md`：层 3 标注被 Card IR 取代。

**P4 接管正式复习流程的前置条件（仍未满足）**：`QA` 三方比对目前只完成 WIN 侧，
Android 侧（P2）还没出图；回落契约已实现但**尚未在真实复习流程里接线**。

### 12.5 尚未完成

| 项 | 状态 | 归属 |
|---|---|---|
| P2 Android Compose `CardIrView` + IR JSON 模型 + `CardViewerFragment` | **内核完成**（见 §14），三方比对与接线待补 | `AND` |
| P5 Taffy 动态布局 crate（独立 Rust crate + C ABI） | **内核完成**，行内重排待 IR v1.1 | `LAY` |
| hover 弹层插件动态 DOM / `::after` 伪元素冻结 | 未开始 | `IR3` |
| woff2 → otf/ttf 构建期转换 | 未开始 | `IR3` |
| `anki.imageOcclusion.setup()` 编译期语义 | 未开始 | `IR3` |

---

## 13. P5 实测结果：Taffy 布局内核（2026-11-05，第四轮）

交付 `anki-qt/native-layout/`：**独立 Rust crate**（不并入 `backend/` workspace，
因为 `backend/` 是 rslib 的 path dependency，而根 `AGENTS.md` 禁止碰 rslib / DB schema /
同步协议 / apkg 格式），依赖 **Taffy 0.15**（MIT，CSS Block + Flexbox + Grid）。

### 13.1 组成

| 文件 | 内容 |
|---|---|
| `src/ir.rs` | Card IR 数据模型（只解析内核需要的字段） |
| `src/parse.rs` | 已求值 CSS 值的解析（`px` / `%` / `auto` / 关键字 / 轨道列表） |
| `src/convert.rs` | IR 节点 → Taffy `Style` 的映射表；CSS 继承白名单 |
| `src/measure.rs` | 测量：IR 自带测量 + 宿主测量回调 |
| `src/lib.rs` | Rust API + C ABI（`ir_layout_compute` / `ir_layout_compute_measured`） |
| `src/bin/ir_layout_report.rs` | 与编译期 rect 的偏差报告（按节点类型分组） |
| `include/ir_layout.h` | C 头文件 |
| `tests/block_layout.rs` | 门禁：块级几何必须复现编译期结果（8px 预算） |

### 13.2 实测结论

命令：`just layout-report`（默认 JLPT-NEW，编译期宽度 800px）。

`JLPT-NEW` **正面**（33 节点）按节点类型分组：

| 节点类别 | 数量 | 1px 内命中 | 平均位置偏差 | 平均尺寸偏差 | 最大位置/尺寸偏差 |
|---|---|---|---|---|---|
| block | 15 | 6.7% | **3.74 px** | **0.15 px** | 4.50 px / 0.53 px |
| inline | 18 | 0.0% | 53.62 px | 123.90 px | 239.31 px / 580.00 px |

**块级映射本身是对的**：`JLPT-NEW` 正面块级节点最大位置偏差 **4.5px**、
最大尺寸偏差 **0.53px**；`Kana-Basic` 正面块级最大偏差 4.0px。

**行内内容是偏差主因，而且会沿块级流向下传导**：`JLPT-NEW` **答案面**（80 节点）的
块级节点平均位置偏差放大到 **45.6px**、最大 **151px** —— 不是块级映射错了，
而是行盒高度与浏览器不一致，后面的块级兄弟整体下移。

根因在 IR，不在内核：

1. IR 只存行内节点的**最终 rect**，不存它所在的**行盒（line box）**；
   Taffy 排的是树，行盒不在树里。
2. Chromium 对行内元素调用 `getBoundingClientRect()` 返回的是**它跨到的所有行盒的并集**，
   所以一个实际只有 22px 宽的播放按钮在 `Basic` 里报成 `800 x 22`（整行宽）。
3. 编译器把 inline SVG **hoist** 成独立资产后重新挂回父节点，可能让子节点的 rect 落到
   父 rect 之外（`Basic` 答案面：父节点在 y=1089，被 hoist 的 SVG 报 y=307）。

**结论**：要让「任意宽度动态重排」成立，**IR 必须补行盒信息**（IR v1.1），
这是编译器侧的改动，不是内核侧的：
- `frame.rows[]`：每行行盒的 y / 高 / baseline；
- 行内节点补**内容盒**（而不是行盒并集）：`inline_content_rect`；
- hoist 的 SVG 要么保留原 DOM 位置（不进 audio 子树），要么显式标注 `position: absolute`。

在该 IR 升级之前，**IR v0 + 编译期 bounds 快照仍是渲染真源**，内核只负责
「块级结构在任意宽度下的重排」与「行内内容按编译期坐标锚定」这一半。

### 13.3 门禁

- `just check-layout`：`cargo test --release` → **10 单测 + 3 集成 + 1 doctest 全绿**。
  集成测试把「块级几何 ≤ 8px」钉成硬门禁，并要求 9 套 fixture 全部可解析可布局。
- `just layout`：产出 `cdylib`（C++/JNI 侧可用）。

### 13.4 与 P4 的关系

内核**不参与**当前渲染路径：Windows 端仍是 `IRCardWidget` 直接用编译期 rect 绘制
（36 张截图全 PASS）。内核是 v1 的预留件，等 IR v1.1 补上行盒后才会接管。


---

## 14. P2 实测结果：Android 原生渲染器（2026-11-05，第五轮）

交付 `anki-droid/anki-android/AnkiDroid/src/main/java/com/ichi2/anki/pages/cardir/`：
**Android 侧的 Card IR 渲染器**，与 Windows 端（§12.1）对称 —— 同一份 IR，
两个原生渲染器，中间没有任何 HTML。

### 14.1 组成

| 文件 | 内容 |
|---|---|
| `CardIr.kt` | IR 的 kotlinx.serialization 模型 + `CardIrParser`（版本门禁、变体选择） |
| `CardIrStyle.kt` | 已求值 CSS 的取值助手（继承白名单、颜色、长度、字体栈） |
| `CardIrFonts.kt` | 字体解析：扫媒体目录的 otf/ttf/ttc，按 CSS 栈顺序匹配 |
| `CardIrView.kt` | `Canvas` + `drawIntoCanvas` → `android.graphics.Canvas` 绘制 + 命中测试 |
| `CardIrStore.kt` | sidecar 读取（`card_ir/cards/<id>.json`），失败返回 null = 回落信号 |
| `CardIrScreen.kt` | Compose 屏：`Loading` / `Unavailable` / `Ready` 三态 |
| `CardIrFragment.kt` | Fragment + ViewModel（IO 线程读 IR、选变体、载字体与媒体目录） |
| `CardIrDestination.kt` | 入口：`cardIrIntent(context, cardId, title)` |
| `res/layout/page_card_ir.xml` | Toolbar + ComposeView（照 `page_card_info.xml`） |

**不碰 `AbstractFlashcardViewer`**：这是**新屏**，不替换现有复习流程，不动旧屏的
60+ JS API、MathJax、手势与崩溃恢复。IR 缺失 / 损坏 / 版本不兼容时返回
`Unavailable`，调用方据此回落 WebView 复习器。

### 14.2 绘制模型

和 Windows 端一样是「绝对坐标直绘」：IR 的 `rect` 就是最终位置，
`Canvas` 整体 `scale` 到设备宽度，节点不参与二次布局。

- 背景 / 边框 / 圆角：`drawBox` + `drawBorders`（四边独立线宽）；
- 文本：**逐 run** `drawText`，基线在行盒内垂直居中；
- 图片：`BitmapFactory` 从媒体目录解码，`HashMap` 缓存；
- 音频：自绘 ▶ 三角（Windows 端同款，避开 SVG 光栅化）；
- ruby：`rt` 读音在 `rb` 上方居中，尺寸为基准的 0.5 倍；
- 命中测试：`hitTargets` 逆序命中（后画的在上面），tap 触发 `onAction`。

### 14.3 门禁

```
./gradlew :AnkiDroid:compileFullDebugKotlin        # 主源码
./gradlew :AnkiDroid:testFullDebugUnitTest \
    --tests "com.ichi2.anki.pages.cardir.CardIrTest"  # 12 个测试全绿
```

覆盖：IR 解析、版本拒绝、坏 JSON、变体选择（深色/宽度回退）、
继承白名单（几何属性**不可**继承）、颜色、长度、字体栈、sidecar 读写。

**跨平台颜色一致性**：Android 与 Windows 两端都用**四舍五入**把 `rgba()` 的
alpha 映射到 0-255（早期两处都是截断，`rgba(0,0,0,0.5)` 会得到 127 而不是 128），
否则同一张卡在两端会差一个 alpha 档，三方比对必然失败。

### 14.4 尚未完成

| 项 | 说明 |
|---|---|
| Android 侧三方比对 | `QA` 目前只有 WIN 侧出图；Android 需要 instrumented test 出图 |
| 复习流程接线 | 回落契约已实现，但**尚未在真实复习流程里接线**（同 §12.5 的前置条件） |
| 行内重排 | 同 §13.2：IR 缺行盒，Android 端同样是「编译期坐标锚定」，不是动态重排 |
| woff2 字体 | `CardIrFonts` 只认 otf/ttf/ttc；卡片自带的 woff2 需先转换（IR3） |
