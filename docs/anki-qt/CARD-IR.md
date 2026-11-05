# Card IR — 原生卡片渲染

复习界面不再由 WebView 渲染 HTML，而是由 **Card IR**（卡片中间表示）驱动：模板的 JS 在**编译期**
执行完、CSS 在**编译期**求值成具体属性、布局在**编译期**量出绝对 rect，产物是纯数据 JSON。
运行时不需要 HTML / CSS 引擎 / DOM / 浏览器。

计划与协议：`../native-card-render/PLAN.md`、`../native-card-render/TASKS.md`、
`../native-card-render/schema/card_ir.schema.json`。

## 分层

```
编译期（不进 App）                     运行时（进 App）
─────────────────────────────         ────────────────────────────────
rslib 渲染 → HTML/CSS/JS 片段
        ↓  headless Chromium
Card IR（纯数据 JSON）
        ↓                             IrCardWidget（QPainter 自绘）
                                     ├─ 绘制：box / text / image / svg / audio / ruby / input
                                     └─ 行为：signal 交给宿主
```

- **IR 是唯一真源**：IR 里没有选择器、没有 `var()` / `calc()` / `url()`、没有脚本。
  任何平台侧「顺手改一下 IR 语义」都不允许，要改先改 schema + 编译器并重新生成 fixture。
- **WebView 只剩两个位置**：① 编译期（把模板冻结成 IR 的 headless Chromium）；
  ② 回落通道（IR 缺失 / 损坏 / 版本不兼容 / 模板 `unsupported` 时，复习流程照常走现有 WebView）。

## 代码

| 文件 | 作用 |
|---|---|
| `src/ir_card.h` / `src/ir_card.cpp` | IR 只读模型：JSON 解析、变体选择、样式合并、颜色/长度解析、字体构造 |
| `src/ir_card_widget.h` / `src/ir_card_widget.cpp` | QPainter 渲染控件：按 rect 画树、分发行为原语 |
| `tools/ir_card_shots.cpp` | 把 fixture 渲染成 PNG，供 QA 比对 |
| `tools/ir_card_compare.cpp` | QA 门禁：与编译期 Chromium 截图逐区域比对 |
| `tests/tst_ir_card.cpp` | offscreen 门禁（7 个用例） |

`anki_ir` 静态库**故意不链 `anki_core`**：这条路径上不得出现 WebView2 / QtWebEngine。

## 变体选择

IR 的变体 key 形如 `light@800x1` / `dark@800x1`。`Document::selectFrame()` 的策略：

1. 主题、宽度、缩放三者全命中 → 直接用；
2. 同主题里宽度最接近的 → 用它，并在 `variantInUse()` 里回报实际用的变体；
3. 该面实在没有 → 退回该面的任意变体。

夜间模式与字号的运行时参数在 v1 之前靠预生成变体矩阵覆盖；v1 引入动态布局内核（Taffy）后
可以取消这个矩阵。

## 字体

- 卡片自带的字体（`@font-face` 指向的 otf/ttf）随媒体目录一起注册：
  `setMediaDirectory()` 扫描 `*.otf/*.ttf/*.ttc/*.otc`，`QFontDatabase::addApplicationFont` 注册，
  并把 CSS 族名（`"Source Han Serif JP"`）映射到文件（`_SourceHanSerifJP-Medium.otf`）。
- 字体栈末尾固定补 `Segoe UI Emoji` / `Segoe UI Symbol` / `Microsoft YaHei` / `Arial` / `sans-serif`：
  Chromium 逐字符做字体回退，Qt 也逐字符走字体列表，但只走你给它的那些，所以回退链要写死。
  这条链**不按本机字体库过滤** —— 过滤掉之后，恰恰在字体库为空时（offscreen 插件不提供系统字体）
  emoji 会变成豆腐块。
- **offscreen 平台插件不提供任何系统字体**。所有 headless 运行必须设
  `QT_QPA_FONTDIR=C:/Windows/Fonts`，否则截图里全是豆腐块。CMake 里的 `ir_card` 门禁已经设好；
  `ir_card_shots` 自己会兜底设置。

## 行为原语

渲染器**不实现任何行为**，只发 signal，由宿主决定怎么办：

| signal | 含义 |
|---|---|
| `playAudioRequested(src)` | 播放媒体文件（`src` 是媒体文件名，可能含日文与全角字符） |
| `revealClozeRequested(nodeId)` | 显示 cloze 答案 |
| `toggleRequested(nodeId)` | 切换元素显隐 |
| `showPanelRequested(group, nodeId)` | 展开悬停/点击面板 |
| `openLinkRequested(url)` | 打开链接 |
| `hostCommandRequested(command)` | 宿主命令（`feedback` / `lookup` / `toggle-furigana` / `show-left` / `show-right` / `play-video`） |

## QA 门禁

编译期 Chromium 截图（`fixtures/screenshots/<notetype>/`）是参考图，原生渲染是待测图。
`ir_card_compare` 先用 IR 的节点矩形把每个像素归类（background / box / text / image / widget），
再按类别分别设阈值：

- **软差异**（每通道 > 24）只报告不判定：文字抗锯齿、字形栅格化差异属于正常现象
  （Skia 与 Qt 的 FreeType/DirectWrite 路径不同，合成粗体的算法也不同）。
- **硬差异**（每通道 > 96）按区域预算判定：背景与边框最紧，文字最松。
- **文字结构检查**：逐 run 比较墨迹像素数与墨迹包围盒。这一层抓的是「文字缺失 / 被裁 / 位置错了」，
  与字形差异无关。

`text` 区域预算放宽的前提是**两端用的是同一套字体文件**；如果 IR 的 `font-family` 指向的族名
与本机注册的族名对不上，两端会画不同的字形，预算再宽也只是掩盖问题。

## 门禁命令

```bash
just build anki_ir          # 只建渲染库
just check-ir               # offscreen 门禁（7 个用例）
just shots                  # 渲染 fixture 到 out/ir-shots
```

手工跑比对（需要编译期参考图）：

```bash
out/build/ir_card_shots.exe docs/native-card-render/fixtures out/ir-shots \
    --media <媒体目录> --assets docs/native-card-render/fixtures/assets
out/build/ir_card_compare.exe \
    --reference docs/native-card-render/fixtures/screenshots \
    --rendered out/ir-shots \
    --ir docs/native-card-render/fixtures \
    --report out/ir-shots/report.json --diff out/ir-shots/diff
```
