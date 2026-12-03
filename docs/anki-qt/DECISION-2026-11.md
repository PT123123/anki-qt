# 决策记录：桌面端走真 C++ Qt6（代号 cppqt6 落地）

- 日期：2026-11-05
- 状态：**已立项**。本文件取代 `../desktop-rewrite/DECISION-2026-09.md` 的 §2.3「Qt（C++）：淘汰」结论，
  并推翻 `../desktop-rewrite/PLAN.md` §0 把 cppqt6 解释为「Python + PyQt6」的钉死条款。
- 工程目录：`anki-qt/`（独立于 `anki-desktop/` 的两棵子树之外，不进 anki-desktop 的 git）。

## 1. 用户拍定的三条（2026-11-05 会话）

| 维度 | 选择 | 被否掉的替代 |
|---|---|---|
| 路线 | 真 C++ Qt6 新客户端 | 继续 PyQt6 增量看板（T1–T17） |
| 界面层 | **Qt Widgets 重写外壳**，WebView2 只渲染卡片内容区 | Qt 壳托管官方 `ts/` SvelteKit 界面 |
| 后端 | **新起 Rust cdylib，走 protobuf 服务面** | Qt 起 Python 后端子进程 |

## 2. 为什么旧结论作废

`DECISION-2026-09.md` §2.3 淘汰 C++ Qt 的两条理由，今天都不成立了：

1. **「Qt WebEngine +200MB、构建极慢」** → 本方案不链 QtWebEngine。改用**系统 WebView2**，
   SDK 已在 `anki-qt/third_party/webview2-sdk/`（`build/native/include/WebView2.h` +
   `build/native/x64/WebView2Loader.dll`）。Windows 上 WebView2 由 Edge 运行时提供，增量体积≈0。
   这正是那份调研自己推荐的形态（「仅 Windows 之后 WebView2 体积≈0，原生壳+系统 webview 渲染卡片
   是 AnkiMobile/AnkiDroid 验证过的模式」），只是宿主语言从 Rust 换成了 C++。
2. **「复用 rslib 无绑定、要自写 FFI」** → 半对：rslib 确实没有 crates.io 发布、没有 C ABI。
   但**非 Python 宿主的官方在用入口已经存在**：AnkiDroid 不用 Python，走
   `(service_index, method_index, bytes)` 二进制 protobuf。Rust 侧入口是
   `anki::backend::init_backend(&[u8])`（`anki-desktop/rslib/src/backend/mod.rs:70`）和 codegen 出来的
   `Backend::run_service_method(&self, service, method, input) -> Result<Vec<u8>, Vec<u8>>`
   （模板在 `anki-desktop/rslib/rust_interface.rs:139-163`，失败时返回编码后的 `anki.backend.BackendError`）。
   pyo3 那层（`pylib/rsbridge/lib.rs:57`）包的也就是这一颗。所谓「无绑定」只是没人写过第二层壳。

## 3. 本机事实（都是现查的，不是回忆）

- 工具链齐备：`C:\Qt\6.8.3\msvc2022_64`、MSVC 2022（Community + BuildTools）、
  CMake `C:\Program Files\CMake\bin\cmake`、ninja `C:\Strawberry\c\bin`。
- `anki-desktop/` 已整套构建过：`out/rust` 3.5G  cargo 产物、`out/rslib/proto/descriptors.bin`、
  `out/extracted/protoc/bin/protoc.exe`、`out/pylib/anki/_rsbridge.pyd`、`out/sveltekit/`。
  → 新 cdylib 用 `rust-toolchain.toml` pin 的 **1.97.1**（`anki-desktop/rust-toolchain.toml`），
  并把 `CARGO_TARGET_DIR` 指到 `anki-desktop/out/rust` 复用缓存。
- 服务/方法下标取自一手产物 `out/pylib/anki/_backend_generated.py`：
  `open_collection=(3,0)`、`close_collection=(3,1)`、`add_deck=(7,1)`、`get_deck_names=(7,13)`。
  下标是协议的一部分，写死在 `anki-qt/backend/src/api.rs`，并由门与生成产物对账。

## 4. 边界（禁区沿用）

`anki-desktop/` 的 `rslib/`（Rust 核心）、`pylib/anki`、db schema、同步协议、apkg/colpkg 格式
**一律不改**。`anki-qt/backend` 只以 **path 依赖**方式消费 rslib，产物落 `out/rust` 缓存目录；
任何「为接入 C++ 而修改 rslib」的冲动都要先回到本文件改决策，不许直接动手。

同时保留的底线（`DECISION-2026-09.md` §2.2，仍然成立），**但卡片区这一条已被 2026-11-05 的
Card IR 决议取代**（见 §6）：

- **卡片正反面内容必须达到 webview 级渲染效果**（任意用户 HTML/CSS/JS/KaTeX/媒体）——
  这条**底线本身不变**，变的是实现路径：**运行时以 Card IR 为唯一真源**，WebView2 降级为
  编译期工具与回落通道，不再是卡片区的硬要求。

## 6. 卡片渲染：Card IR 取代 WebView 运行时（2026-11-05 追加）

### 决议

复习界面运行时**以 Card IR 为唯一真源**：模板 JS 在编译期执行完、CSS 在编译期求值成具体属性、
布局在编译期量出绝对 rect，产物是纯数据 JSON；运行时不需要 HTML / CSS 引擎 / DOM。
**WebView 只允许出现在两个位置**：① 编译期（把模板冻结成 IR 的 headless Chromium）；
② 回落通道（IR 缺失 / 损坏 / 版本不兼容 / 模板 unsupported 时，复习流程必须照常工作）。

### 实测依据（不是框架偏好，是数据）

- 解开真实 `collection-20261105.colpkg`（830 MB，zstd + protobuf）：25,046 笔记 / 29,639 卡 /
  34 笔记类型 / 46 模板 / 40,059 媒体。按笔记加权：静态 4.4% / 需 CSS 39.2% / 需 DOM+JS 56.5%。
- 9 套真实模板双面双变体编译通过并通过 IR 校验，加权覆盖 **92.7%** 笔记。
- Windows 端 QPainter 渲染与编译期 Chromium 截图**逐区域比对通过**（同一 800×489 / 800×587
  画布，文字抗锯齿差异与背景/边框差异分开设阈值）。

### 为什么不是「保留 WebView 运行时」

WebView 的存在理由是浏览器级的 HTML/CSS/JS 求值。把这部分**搬到编译期**之后，
运行时就没有任何东西需要浏览器；Android 侧的 WebView 是系统组件、0 MB 增量，
所以「省包体」从来不是理由 —— 真正的理由是**同一份 IR 能在两个平台上给出一致的像素结果**，
并且卡片交互（音频、cloze、悬停面板）可以走原生通路而不是 JS 桥。

### 放弃的备选

备选 B 是「定义原生卡片格式、放弃 apkg 互通」。不采用的理由：apkg 是 Anki 的事实标准，
放弃它等于放弃整个生态；A2 路线保留了 apkg 互通（IR 存在集合旁边的 sidecar 里，
不进 `collection.anki21b`、不改 apkg 格式、不改同步协议）。

### 前置条件

P4（接管复习流程）之前必须完成：
1. `docs/native-card-render/PLAN.md` 的 QA 基线通过（编译期 Chromium ↔ 原生渲染逐区域比对）；
2. 回落契约可用（IR 缺失 / 损坏 / unsupported 时自动回落现有 WebView 复习流程，绝不阻断复习）。

在 P4 接管复习流程之前，**不得改动现有复习流程的任何逻辑**。

## 5. 未决

- ~~Qt Widgets 里嵌 WebView2 的宿主方式~~ **已定并验证（2026-11-05）**：
  `CreateCoreWebView2EnvironmentWithOptions(nullptr, AppData/anki-qt/webview2 | $ANKI_QT_DATA_DIR, …)`
  + `CreateCoreWebView2Controller(widget->winId())`，`CardHost` 用 `WA_NativeWindow` 自持 HWND，
  `resize/show/hide` 同步 `put_Bounds`/`put_IsVisible`，内容走 `NavigateToString`。
  门 `just check-card` **必须真窗口**（offscreen 没有 HWND，起不来）。
  仍未决：本地媒体/`_anki` 资源走 `SetVirtualHostNameToFolderMapping` 还是自定义 URI scheme。
- 复习器/牌组树/浏览器这些「官方用 Svelte 写」的界面，在 Widgets 外壳里逐屏重做的顺序与取舍
  （`../desktop-rewrite/` 那套 PyQt6 QWidget 的实现可当交互语义参考，代码不能直接搬）。
- 打包：Qt6 core+widgets、WebView2Loader.dll、`anki_cxx.dll`（crt-static，自带 CRT）如何出包。
- 与现有 `native_deck_browser` / `native_toolbars` 两个 PyQt6 开关的关系（先不动 anki-desktop）。
- WebView2 运行时 API 版本：`evalJs` 依赖 `ICoreWebView2_21`（本机 Edge 运行时够用）。普通
  `ExecuteScript` 会把抛异常的脚本报成 `S_OK`+`null`，跟合法返回 null 分不开，故不用它；
  运行时太旧时 `evalJs` 直接判失败，不做降级分支。

## 7. 主版本切换评估（2026-12-03）

### 结论

分两种口径，答案不同：

| 口径 | 结论 |
|---|---|
| **Windows 单机日常主客户端** | **可以切换**。复习/浏览/编辑/管理/导入导出/统计/局域网同步都有闭环，39 个 CTest 门全绿（含真 dll、真窗口 WebView2、Rust 布局核）。 |
| **完全替代官方 Anki 桌面** | **暂不可以**。三个硬缺口见下表，其中 AnkiWeb 同步与 Python 插件不是补几刀能解决的量级。 |

### 已满足（可日常使用）

- 复习闭环：队列、四档评分、撤销、暂停/埋藏、标记、类型答案、音频/TTS、预计时间、卡片信息、
  角标复习、速度反馈。
- 浏览与批量：搜索语法构建器、保存搜索、列表列、标签树、批量改笔记类型/字段、查找替换。
- 编辑：新增/修改笔记、冻结字段、格式与挖空快捷键、剪贴板图片直接入库、录音、媒体导入。
- 管理：牌组增删改/移动/筛选牌组/自定义学习、牌组选项与预设、FSRS 训练与两种模拟、
  笔记类型字段/模板/渲染。
- 数据：导入 apkg（选择器也接受 colpkg，按合并导入）、CSV、JSON，导出全库 .apkg 备份、
  分牌组 .apkg 与 CSV，备份、检查数据库、媒体回收站。
- 统计、AnkiConnect、局域网同步（含 apkg 数据面）、图像遮挡创建/编辑（B63–B67）。
- 质量门：`just verify` = Rust probe + 编译 + 全部 CTest（39）+ 布局核；GUI 门用 junit 报告取证。

### 缺口与影响

| 缺口 | 影响 | 量级 |
|---|---|---|
| **AnkiWeb 同步**（`sync.proto` 9 个 RPC：login/status/collection/media/full upload…） | 与手机/AnkiDroid 的官方同步断开，只能用局域网同步或手动 apkg | 大（4–5 刀） |
| **Python 插件生态**（`.ankiaddon` 无法在 C++ 壳里运行；目前只按需移植了 B17–B29 的若干常用插件功能） | 依赖第三方插件的用户无法迁移 | 结构性，无解；只能继续扩充移植清单 |
| **整库恢复/切换集合**（`.colpkg` 只能按合并导入；`ImportCollectionPackage` 的整库替换语义未接，也没有 profile/打开已有集合） | 从备份回滚、多集合并存都只能靠手动换目录 | 小–中 |
| 多语言 | 界面全中文硬编码，分发给他人受限 | 中 |
| 平台 | Windows only（WebView2、CNG、Win32 剪贴板） | 结构性 |
| 发布形态 | `just package` 出 zip + install.ps1，无签名、无自动更新、无 MSI | 中 |
| 卡片区 | 仍走 WebView2 运行时，Card IR 的 P4 接管未完成（不影响可用性） | 已排期 |

### 建议的切换步骤（按上表第一口径）

1. 用官方客户端导出一份真实集合的 `.colpkg` 作为回滚点。
2. 把副本放进独立目录，用 `ANKI_QT_COL_DIR` 指向它，双开跑一周：核对卡片渲染、媒体、
   导入导出、撤销、备份、局域网同步。
3. 无差异后把 cppqt6 设为日常入口；官方客户端保留给 AnkiWeb 同步与插件。
4. 若要升到「完全替代」口径，按此顺序补：整库恢复/切换集合 → AnkiWeb 同步 →
   i18n → 富文本编辑器与插件移植清单。
