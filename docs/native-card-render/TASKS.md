# 原生卡片渲染 — 任务分派

> 上游：[PLAN.md](PLAN.md)｜协议唯一真源：[schema/card_ir.schema.json](schema/card_ir.schema.json)
> 公共 fixture：`fixtures/*.card.json`（P0.1 已产出 **9 套真实模板 IR**，双面双变体，见 `fixtures/coverage.json`）
>
> **给进场 agent 的共同前提**
> 1. 本目录现位于 `anki-qt/docs/native-card-render/`，**随 `anki-qt` 仓库提交**；
>    改动只允许落在本目录与 `anki-qt` 的 Card IR 相关文件里，**不要修改现有复习流程的任何代码**。
> 2. 根 `AGENTS.md` 硬约束：不得改 `rslib/`、`pylib/anki`、DB schema、同步协议、apkg 格式；
>    `anki-qt/backend` 对 rslib 只能走 path dependency；`anki-desktop/` 有另一个 agent 未提交的 PyQt6 工作，不要 stage/commit。
> 3. 共享工作树：动手前先 `git status` 看有没有别人的改动；`anki-qt` 读构建门禁前先 `just compile`，并确认产物 mtime 比源文件新。
> 4. 每个 PR/变更只做本任务卡范围；验收标准没达成不要标完成。
> 5. IR 是**唯一真源**。任何平台侧「顺手改一下 IR 语义」都不允许，要改先提 `IR` 任务。

公共输入契约（所有渲染/测试任务都以此为准）：

```
Card IR v0.1 = {
  ir_version, card_id, notetype,
  source:   { template_sha256, css_sha256, compiler, chromium, compiled_at },
  assets:   [ { name, sha256, kind, bytes } ],
  variants: [ "light@800x1", ... ],
  sides: {
    question|answer: {
      "<variant>": { width, height, root: Node, node_count, text_run_count }
    }
  },
  behaviors: [ { kind, target, ... } ],
  trace: [...], warnings: [...]
}
Node = { id, type, tag?, attrs?, text?, src?, style: {求值后具体值}, rect:{x,y,w,h}, runs?, children[], actions[] }
Frame = { width, height, root, node_count, text_run_count, hover_deltas?, hover_rule_count?, hover_trigger_count? }
```

`style` 里没有选择器、`var()`、`calc()`、继承待决；`rect` 相对卡片内容区左上角，单位 CSS px。
节点 `type`：`text|box|image|svg|ruby|audio|cloze|break|input`。
行为 `kind`：`play-audio|replay-audio|reveal-cloze|toggle|show-panel|open-link|host-command|check-answer`。
`trigger`：`click|tap|hover|auto|input`；`on`：`click|tap|hover|reveal|load|input`。
`input` 节点 = typed-answer 输入框（`{{type:...}}`），行为 `check-answer`。
`host-command` = 宿主命令（`feedback` / `lookup` / `toggle-furigana` / `show-left` / `show-right` / `play-video` / `unmapped`），
渲染器以 signal/回调交给宿主，**不要自己实现对话框或查词**。
`frame.hover_deltas[group][nodeId][prop]` = tap 时把该组差值覆盖到节点 style；`hover_rule_count>0` 且
`hover_trigger_count=0` 表示 CSS 有悬停规则但本卡 DOM 没有触发元素（正常，不是 bug）。

P0 实测补充（渲染器必须知道）：
- `audio` 节点的 `src` 是**媒体文件名**（可能含日文与全角字符，如 `やすい_ヤス＼イ_2_NHK-2016.mp3`），实体在 sidecar `assets/`。
- 隐藏容器里的音频节点 `rect` 可能是 `0x0`（fixture 中 answer 侧 id=31）：**跳过绘制，但仍要注册 `play-audio` 行为**。
- `behaviors[]` 已按 `src` 去重；`actions[]` 是节点级绑定，两者都要处理。
- 未分类的 inline handler 会以 `toggle` + `target=<handler 摘要>` 出现（`feedback()` 之类），`QA` 要把这类列为待映射项，不要当成已实现。
- `ruby`/`rb`/`rt` 已在 answer 侧出现，`rect` 只给整体框，`rt` 的居中定位需要渲染器自己算。
- `audio` 节点若在 `#autoplay` 容器内，其 `trigger` 是 `auto` / `on` 是 `load`：**显示该面时自动播放**，不是等点击。
- `input` 节点目前只在 `Cloze_Jap.card.json` 出现（每面每变体 1 个），按 `rect` 画原生输入框即可。
- 3 个 woff2 字体仍在 `assets` 里，编译器会输出 warning；平台侧需构建期转换或字体回退，见 `PLAN.md` §11。

---

## [IR] IR 协议 + 编译期编译器 — ✅ P0 已完成（本 agent）

**交付**：`schema/card_ir.schema.json`、
`compiler/{dump_bundle.py,zstd_batch.mjs,compile_card.mjs,host_stubs.js,validate.mjs,batch_compile.mjs,summarize.mjs,README.md}`、
`fixtures/*.card.json`（9 套）+ `fixtures/coverage.json`。

**已验收**：真实 `JLPT-NEW` 卡片经 headless Chromium 编译成 IR，schema 校验通过，
IR 中无 `<script` / `url(` / `var(` / 选择器残留。
P0.1 追加：9 套真实模板批量编译通过、加权覆盖 92.7% 笔记、`summarize.mjs` 全部 `valid`，
宿主标记（`[[type:]]` / 音频 / tts）残留检测已纳入门禁。

**禁止后续 agent 做的事**：不要在平台侧另造一套 IR 变体；需要加节点类型/字段时，先改 schema + 编译器并重新生成 fixture，再通知 `WIN`/`AND`/`QA`。

---

## [WIN] Windows 原生渲染器 — ✅ P1 已完成（本 agent）

**交付**：`anki-qt/src/ir_card.{h,cpp}`（IR 读取与样式继承）、
`anki-qt/src/ir_card_widget.{h,cpp}`（`QPainter` 自绘）、
`anki-qt/tests/tst_ir_card.cpp`（离屏门禁，7 用例）、
`anki-qt/tests/data/card-ir/*.card.json`（门禁 fixture）、
`anki-qt/tools/ir_card_shots.cpp`（出图）、`anki-qt/tools/font_probe.cpp`（字体诊断）、
`anki-qt/docs/anki-qt/CARD-IR.md`（分层与陷阱说明）。

**落点实际做法**（与原任务卡的差异已同步）：
- `CMakeLists.txt` 新增静态库 `anki_ir`，**故意不链 `anki_core`** → 该路径不可能创建 WebView2 实例。
- 唯一新增 Qt 模块是 `Qt6::Svg`。
- 变体选择、行为原语以 signal 形式抛出，不在渲染器里实现播放器。

**已验收**：9 套真实模板 × 双面 × 双变体 = **36 张截图全部 PASS**（`ir_card_compare` exit=0）；
画布尺寸与 Chromium 完全一致；`Basic` 的 ASCII 文本像素级完全相同。
字体回退、空白折叠、音频按钮 SVG 三处坑的实测记录见 `PLAN.md` §12.1。

---

## [AND] Android 原生渲染器 — ✅ P2 内核完成（出图与三方比对待补）

**目标**：在 `anki-droid/anki-android` 新增 Compose `CardIrView`，能画同一份 fixture。

**输入契约**：同上，IR JSON 解析到 Kotlin data class（可用现有 JSON 库，不要引入新的序列化框架）。

**落点**（已核实）：新屏已经在用 Compose —— `LanSyncScreen`、`CardInfoScreen`、`DeckOptionsScreen`、
`CongratsScreen`、`AnkiPackageImporterFragment`。卡片屏沿用 Compose 最自然。
**只挂新屏 `CardViewerFragment`；旧屏 `AbstractFlashcardViewer` 的 60+ JS API、MathJax、手势、崩溃恢复一律不要碰。**

**交付**：
1. `CardIrView` Composable：按 `rect` 布局（v0 用 `Modifier.offset/size` 或自定义 `Layout`），
   文本用 `AnnotatedString` / `drawText`，`ruby` 用自定义 `Layout` 手工定位，`svg`/图片走现有 Coil 或 `Image` 通路。
2. 行为原语分发；`:hover` 类 `show-panel` 在 Android 统一改为 tap 触发（这是编译期决定的语义，渲染器只需按 `trigger` 字段执行）。
3. 变体选择：`theme` 跟随系统深色模式，`width` 取当前可用宽度最接近档，`scale` 跟随用户字号设置。
4. 独立预览 / instrumented test，输出截图供 `QA` 比对。

**验收**：fixture 双面两变体可渲染；`just verify` 两个门禁（`BuildMemoryBudgetTest` 等）保持全绿；
新增代码不引入 WebView 依赖、不增加 APK 里的浏览器内核；**不要改 `BuildMemoryBudgetTest` 的预算值来掩盖回归**。

**依赖**：`IR`。**可与 `WIN` / `QA` 并行。**

**已交付**（2026-11-05，见 `PLAN.md` §14）：

`anki-droid/anki-android/AnkiDroid/src/main/java/com/ichi2/anki/pages/cardir/`
—— `CardIr.kt`（IR 模型 + 版本门禁 + 变体选择）、`CardIrStyle.kt`（继承白名单 / 颜色 / 长度 / 字体栈）、
`CardIrFonts.kt`（媒体目录字体匹配）、`CardIrView.kt`（Compose `Canvas` → `android.graphics.Canvas` 直绘）、
`CardIrStore.kt`（sidecar 读取，失败 = 回落信号）、`CardIrScreen.kt` / `CardIrFragment.kt` / `CardIrDestination.kt`、
`res/layout/page_card_ir.xml`。

门禁：`compileFullDebugKotlin` 通过；`CardIrTest` **12 个测试全绿**。
**新屏，未接线**：`AbstractFlashcardViewer` 一行未动。

**待补**：Android 侧 instrumented test 出图（喂给 `QA` 做三方比对）、接进复习流程、
woff2 字体转换（IR3）、行内重排（IR v1.1）。

---

## [QA] 三方截图比对与回归基线 — ✅ P3 已完成（WIN 侧；AND 侧待 P2）

**交付**：`anki-qt/tools/ir_card_compare.cpp`（原生侧比对）、`anki-qt/tools/ir_card_shots.cpp`（出图）、
`anki-qt/justfile` 的 `shots` / `check-qa` recipe。

**已实现**：
- **区域化容差**：Background / Box / Text / Image / Widget 各有独立预算（表见 `PLAN.md` §12.2）；
  软差异（delta>24）只报告，硬差异（delta>96）按预算判定。
- **结构检查**：逐 run 比较墨迹计数与墨迹包围盒，抓「字画在别处」这类像素预算抓不到的错。
- 无参考图 → SKIP，不计失败。
- **已跑通**：9 套 × 双面双变体 = 36 张全 PASS，exit=0。

**IR 纯净度检查**：`compiler/validate.mjs` 已覆盖（不得出现 `<script` / `url(` / `var(` / 选择器文本），
`just check-qa` 之前的编译链上已接。

**AND 侧仍缺**：Android 出图入口（P2 交付后补齐三方比对）。

**依赖**：`WIN` 已完成；`AND` 出图后补三方。

---

## [STO] IR 落盘、失效与导入管线 — ✅ P4 存储侧已完成（本 agent）

**目标**：让 IR 真正随库分发，并在模板变更时自动失效重编译；全程不碰 DB schema / apkg / 同步协议。

**硬约束**：不进 `collection.anki21b`、不改 apkg 格式、不改同步协议、不改 `rslib/`。

**已交付**：`anki-qt/src/card_ir_store.{h,cpp}` + `anki-qt/tests/tst_card_ir_store.cpp`（13 用例全绿）。

1. **sidecar**：`card_ir/cards/<card_id>.json`，资产 `card_ir/assets/<sha256>`（内容寻址，同资源只存一份）。
2. **原子替换**：写用 `QSaveFile`（临时文件 + rename）；写前校验 JSON 与 `ir_version`。
3. **损坏检测**：读失败**返回错误而不是抛异常**，损坏即视为「没有 IR」。
4. **失效规则**：`isStale` 比对 `source.template_sha256` / `css_sha256`；缺 IR 也算 stale。
5. **回落契约**：缺 IR / 损坏 / 版本不兼容 → 回落到现有 WebView 复习流程，绝不阻断复习。
6. **配额**：`totalBytes` 统计 + 临时文件清理已实现；29,639 张卡的实测体积上限待真实库上量。

**尚未做**：导入触发点（`AnkiPackageImporterFragment` 与桌面导入流程）与同步传输策略 ——
依赖 P2 的 Android 侧渲染器可用后再接线。

**依赖**：`WIN` 已完成；`AND` 可用后接导入触发点。

---

## [LAY] Taffy 动态布局内核（IR v1） — ✅ 内核完成，行内重排待 IR v1.1（本 agent）

**目标**：把 v0 的 bounds 快照换成真实布局计算，支持任意宽度/字号，不再预生成变体矩阵。

**技术决定**：共享布局内核选 **Taffy 0.15**（Rust / MIT，实现 CSS Block + Flexbox + Grid；纯布局、不绘制、不读字体，
文本与图片测量经回调交回平台）。备选 Yoga 只有 flex、grid 实验性、无 block flow，会在本库 4 套 flex / 3 套 grid / 大量 `display:block` 上留缺口，不采用。
`rslib/Cargo.toml` 目前**没有** taffy / yoga / skia 依赖。

**落点约束**：不得从 `anki-qt/backend` 改 rslib；新建**独立 Rust crate**
（已放在 `anki-qt/native-layout/`，自带 Cargo.toml，**不并入 backend workspace**），
产出 `cdylib` + C ABI 头供 C++ 调用，Android 侧走 JNI 或 UniFFI。不要动现有 workspace 的 `Cargo.toml` members。

**已核实**：`cargo search taffy` 可达，`taffy = "0.15.1"` 存在（Rust / MIT）；本机 `cargo 1.98.0`。

**已交付**：
- `src/{ir,parse,convert,measure,lib}.rs`：IR 模型 → Taffy `Style` 映射、CSS 继承白名单、
  IR 自带测量 + 宿主测量回调、Rust API + C ABI（`ir_layout_compute` / `ir_layout_compute_measured`）。
- `src/bin/ir_layout_report.rs`：与编译期 rect 的偏差报告（按 block / inline 分组）。
- `include/ir_layout.h`：C 头文件。
- `tests/block_layout.rs`：门禁（块级几何 ≤ 8px；9 套 fixture 全部可解析可布局）。
- 命令：`just layout` / `just check-layout` / `just layout-report`。

**实测**：`JLPT-NEW` 正面（编译期宽度 800px）**块级**节点最大位置偏差 **4.5px**、
最大尺寸偏差 **0.53px**；`Kana-Basic` 正面块级最大 4.0px。
行内节点偏差大（平均 53.6px），且会沿块级流向下传导（答案面块级平均漂到 45.6px）。

**缺口（属 IR3，不是内核问题）**：IR v0 不存行盒（line box），行内元素只存最终 rect，
而 Chromium 的 `getBoundingClientRect()` 对行内元素返回**行盒并集**（22px 的播放按钮报成 800px 宽）。
要让行内内容可重排，编译器需输出 `frame.rows[]`（行盒 y/高/baseline）与行内节点的**内容盒**，
并修正 hoist SVG 的父子关系。

**依赖**：`QA` 基线已有；**接管渲染前必须先做 IR v1.1**。当前内核不参与渲染路径，
Windows 端仍用编译期 bounds 快照。

---

## [DOC] 硬约束文档修订 — ✅ 已完成（本 agent）

**目标**：把三份把「卡片必须 WebView 级渲染」写死的文档改成与本决议一致。

**已交付**：
- `anki-qt/docs/anki-qt/DECISION-2026-11.md`：§4 底线保留（不碰 `rslib`/`pylib`/DB schema/同步协议），
  实现路径改写；新增 §6「卡片渲染：Card IR 取代 WebView 运行时」（决议 + 实测依据 +
  为何不保留 WebView 运行时 + 放弃的备选 B + P4 前置条件）。
- 工作区根 `docs/desktop-rewrite/PLAN.md` §2.2 / C4：按同一决议修订。
- `anki-droid/anki-android/docs/development/fork-ui-stack-boundary.md`：层 3 标注被 Card IR 取代，
  新增「Card IR replaces the WebView card surface (2026-11-05 decision)」章节。

**验收**：三份文档不再有与本决议冲突的硬约束；未引入新的「必须 WebView」表述。**已达成。**

---

## [GPUI] Rust + GPUI 桌面客户端 — ✅ 第一个竖切跑通（2026-11-06）

**目标**：在 `anki-gpui/` 用 Rust 实现桌面复习端，直接接 Card IR，卡片路径里没有 WebView。

**落点**：`anki-gpui/`（仓库外新目录，自建 Cargo 包；对 `rslib` 只走 path dependency）。
`src/backend.rs`（`anki_cxx` C ABI 安全封装）、`src/ir.rs`（IR 0.1 读取 + 变体选择）、
`src/compile.rs`（RenderBundle → 编译器 → `card_ir/cards/<id>.json` 缓存）、
`src/ui.rs`（GPUI 场景）、`src/bin/probe.rs`（无窗口探针）。

**实测**（详见 `anki-gpui/README.md`）：
- 真实库探针：50 个牌组、20 张新卡；单卡渲染 ~6 ms，首次编译 ~2.2 s，IR 解析
  question 10 节点 / answer 14 节点，`unsupported = []`。
- 截图：正面图片 + 红色遮挡 SVG（图像遮挡）正确叠放；背面完整显示底部文本。
- 答题闭环：在**副本库**上用「良好」评分，队列 `new=20` → `new=19, learning=1`。

**渲染侧新增的两个坑**（其它端也适用）：
1. IR 把 SVG 资产也标成 `image`，要按扩展名分流；否则会交给栅格图加载器，静默不画。
2. 图像遮挡靠 `z-index`（overlay z=3 / original z=2）决定叠放，不能按 DOM 顺序绘制。
3. GPUI 的 SVG 走 `AssetSource` 且按单色蒙版上色，必须注册文件系统资产源并用文件自带的
   `fill` 作为 tint。

**未做**：行内重排（等 IR v1.1 行盒）、ruby `rt` 居中、音频播放、cloze 切换、typed-answer、
导入触发与同步。

---

## 并行建议（当前状态）

```
已完成 ─┬─> IR (P0/P0.1)
        ├─> WIN (P1) ─┐
        ├─> QA  (P3) ─┤ 36 张截图全 PASS
        ├─> DOC        │
        └─> STO (P4)  ─┘ 13 用例全绿

下一棒 ─┬─> AND (P2)  → Android Compose 渲染器 → 补齐三方比对 → 接导入触发点
        └─> LAY (P5)  → 独立 Rust crate + Taffy 0.15 + C ABI
```

---

## [BATCH] / [IR2] 多模板覆盖集与宿主语义 — ✅ P0.1 已完成（本 agent）

**交付**：`compiler/batch_compile.mjs`、`compiler/summarize.mjs`、`fixtures/*.card.json`（9 套）、
`fixtures/coverage.json`；编译器/schema/validator 同步升级（新增 `input` 节点、`host-command` / `check-answer`
行为、`trigger:auto|input`、`frame.hover_deltas` 与两个计数）。

**已验收**：10 套批量 → 9 套 `ok`、1 套 `no_cards`、0 `dump_failed` / `compile_failed` / `invalid`；
`summarize.mjs` 对 9 份 IR 全部 `valid`，加权覆盖 92.7% 笔记；总产物 1,827 KB。
完整实测与遗留见 `PLAN.md` §11、`compiler/README.md`。

**给 WIN / AND / QA 的影响（契约已变，请重读上面的公共输入契约）**：
- 节点类型多了 `input`，行为多了 `host-command` / `check-answer`，`trigger` 多了 `auto` / `input`。
- `frame.hover_deltas` 是 tap 时要套用的 style 差值；本覆盖集里它为空（无 live trigger），**不要据此认为字段不存在**。
- `Image Occlusion` 用例不可得，QA 覆盖集请用现有 9 套。

**剩余待办（建议新开 IR3 任务，勿在平台侧顺手改）**：
1. hover 弹层的插件动态 DOM / `::after` 伪元素内容冻结（需编译期触发插件 JS 的具体数据条件）。
2. woff2 → otf/ttf 构建期转换（本机无 fontTools/brotli/wawoff2，按约定不擅自装工具）。
3. `anki.imageOcclusion.setup()` 的编译期语义（解析 cloze SVG mask → IR shape 节点）。
4. `unmapped` host command 逐个映射到宿主能力（当前覆盖集里没有 `unmapped`）。
