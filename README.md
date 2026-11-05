# anki-qt

Anki 桌面端的 **C++ Qt6** 重写外壳（代号 cppqt6）。

> 注意：此处的 "cppqt6" 指**真正的 C++ Qt6**，不是 Python/PyQt6。
> `anki-desktop/` 里那套 `docs/desktop-rewrite/` 的 PyQt6 native 线（T1–T17）是另一条独立线，勿混淆。

## 架构

- **Qt 6 Widgets** 写外壳（牌组浏览器、复习器、设置等）。**牌组浏览器是纯原生 Qt 界面，不嵌 WebView**。
- **卡片内容区目前仍由系统 WebView2 渲染**（复习页与浏览器预览）：Windows 上由 Edge 运行时提供，
  增量体积 ≈ 0。Card IR 原生渲染（`IrCardWidget`）已就绪，等运行时的 IR 产线接上后再替换这两个位置。
- **复习页外壳是原生 Qt**：顶部只有返回 + 牌组名，卡片垂直居中；计数 / 计时 / 撤销 / 更多与
  显示答案 / 四颗评级收在底部一块居中的悬浮控制台里（最大 760px，不与卡片内容抢宽度）。两套
  明暗 QSS 按 palette 生成，按钮图标由 QPainter 按 2× 画线稿；深色时给卡片文档加
  `night-mode` / `nightMode` / `data-bs-theme="dark"`，模板自身没有 night 规则时再走 `qt-force-dark`
  兜底；`[sound:]` 标签在注入的脚本里换成内嵌播放按钮。
- **后端走 Rust 核心**：把 anki 的 `rslib` 编成一个 cdylib（`anki_cxx.dll`，crt-static），
  C++ 侧用 `QLibrary` 动态加载，通过 anki 的 **protobuf service 线**
  `run(service, method, bytes)` 与 Rust 通信。`Backend::run_service_method` 是通用的——
  **新增功能只改 C++ 侧（常量 + 编解码），Rust 不动**。
- 手写 protobuf 线格式在 `src/proto_wire.{h,cpp}`（`ankiwire`）；消息编解码按 service 分文件
  （`deck_codec`、`sched_codec`…）。与官方 protobuf 的逐字节对账由 `tests/tst_proto_wire.cpp` 保证。

## 工具链要求

| 组件 | 版本 / 路径 |
|---|---|
| Qt | `6.8.3 msvc2022_64`（`C:\Qt\6.8.3\msvc2022_64`） |
| MSVC | Visual Studio 2022（Community / BuildTools，amd64） |
| CMake | 3.24+ |
| Ninja | 构建生成器 |
| Rust | cargo / rustc（由 `anki-desktop/rust-toolchain.toml` pin，约 1.97–1.98） |
| WebView2 运行时 | 系统 Edge 运行时（Win11 自带；`evalJs` 依赖 `ICoreWebView2_21`） |

### 两个外部依赖（不在本仓库内）

1. **`anki_cxx.dll`**：来自 `anki-desktop` 的 Rust 构建产物
   `../anki-desktop/out/rust/debug/anki_cxx.dll`（path 依赖 rslib，crt-static）。
   可用 `-DANKI_CXX_DLL=<绝对路径>` 覆盖。本仓库**不提交**该 dll。
2. **WebView2 SDK**（vendored，`third_party/webview2-sdk/`，约 49M）：因体积被 `.gitignore` 忽略。
   本地 `just configure` 需要它（`build/native/x64/WebView2Loader.dll.lib`）。
   重新获取：下载 `Microsoft.Web.WebView2` NuGet 包，把其中 `build/native/` 解压到
   `third_party/webview2-sdk/build/native/`。

> 若希望 "clone 即可构建"，可把 `third_party/webview2-sdk/` 从 `.gitignore` 移除并提交的 SDK；
> 当前选择是忽略它（见任务看板 C1 记录）。

## 构建与运行（justfile）

```powershell
just backend          # cargo 编 Rust cdylib（首次需要 anki-desktop 的 rslib 缓存）
just configure        # cmake -S . -B out/build -G Ninja + Qt6 + MSVC
just compile          # cmake --build out/build
just run              # 跑 out/build/anki-qt.exe
just run deck.apkg    # 启动后直接导入这个 .apkg / .colpkg（同一套进度与统计）
just run --review 123 # 直接进入牌组 123 的复习页（取证 / 调试入口）
```

> 所有需要 `cl.exe` 的命令都通过 `Launch-VsDevShell.ps1` 在 MSVC 开发者 shell 里执行。

## 测试门（CTest）

| 命令 | 门 | 说明 |
|---|---|---|
| `just check` | `proto_wire` + `api_index` | 离屏；手写线格式对账 + 三方 service/method 下标对账，**不需要 dll** |
| `just check-backend` | `backend` | **加载真实 `anki_cxx.dll`**；开新库→加牌组→回读→删除等往返 |
| `just check-card` | `card_host` | **真窗口**（WebView2 需要 HWND，不能离屏）；断言 DOM 读回 |
| `just check-e2e` | `window_e2e` | **真窗口**；进程内驱动 `ReviewerView` / `BrowserView`（点按钮、发加速键信号、点表格行）+ DOM 读回 |
| `just check-ir` | `ir_card` `card_ir_store` | 离屏；Card IR 只读模型 + QPainter 渲染 + 运行时 IR 存储（见 `docs/anki-qt/CARD-IR.md`） |
| `just check-layout` | （cargo，不是 CTest） | 原生布局 kernel（Taffy）复现编译期量出的 rect；`native-layout/` |
| `just check-all` | CTest 里**全部**门（现 10 道） | 含真窗口；实时清单用 `ctest --test-dir out/build -N` |
| `just verify` | 全量 | `probe` + `compile` + `check-all` + `check-layout`（2026-11-05 19:2x 实测 1m10s，冷 cargo +33s） |

`verify` **不再手写门清单**：`ir_card` / `card_ir_store` 落地后 `just verify` 还在按老四道绿，
漏跑就是静默漏跑。现在凡 `add_test()` 注册的门自动进 `check-all`，新门不可能被入口忘掉。

约定：`QT_QPA_PLATFORM=offscreen` 用于不需要真实窗口的门；`card_host` 与 `window_e2e` 门必须真窗口。
每道门证明什么、没覆盖到什么：[docs/anki-qt/TESTING.md](docs/anki-qt/TESTING.md)。

## 目录结构

```
anki-qt/
├── CMakeLists.txt          # anki_core 静态库 + anki-qt 可执行 + 4 个测试
├── justfile                # 构建入口（见上）
├── src/
│   ├── proto_wire.{h,cpp}  # ankiwire 手写 protobuf 线格式
│   ├── api.h               # service/method 协议常量（与 api.rs 对账）
│   ├── deck_codec.*        # decks 服务编解码
│   ├── sched_codec.*       # scheduler / card_rendering / notes 编解码
│   ├── anki_backend.{h,cpp}# AnkiBackend：QLibrary 加载 + 门面方法
│   ├── card_host.{h,cpp}   # WebView2 卡片宿主 QWidget（复习页 / 浏览预览）
│   ├── reviewer.{h,cpp}    # 复习页：原生底栏 + 明暗配色 + 音频按钮 / force-dark 注入
│   └── main.cpp            # 主窗口 / 原生牌组浏览器（无 WebView）
├── backend/                # Rust cdylib 桥（anki_backend_init/run/close/...）
│   └── src/{api.rs,lib.rs,bin/anki_probe.rs}
├── tests/                  # tst_proto_wire / tst_backend / tst_api_index / tst_card_host
├── third_party/webview2-sdk/  # vendored，gitignore
└── docs/anki-qt/           # 任务看板 + 决策记录（canonical 单一事实源）
```

## 任务看板与防撞车协议

- **单一事实源（canonical）**：[`docs/anki-qt/TASKS.md`](docs/anki-qt/TASKS.md)。
  立项决策见 [`docs/anki-qt/DECISION-2026-11.md`](docs/anki-qt/DECISION-2026-11.md)。
- 多 agent 协作规则（摘要）：
  1. 开工前读看板；认领即写 `认领者` + `认领时间`，状态转 🟡。
  2. **禁止抢锁**：不得认领他人 🟡/🟢 的任务，只领 🔲。
  3. 超时接管：🟡 任务超 24h 无进展可接管。
  4. **枢纽/共享文件**（`api.h`、`anki_backend.*`、`proto_wire.*`、`deck_codec.*`、
     `sched_codec.*`、`main.cpp`、`CMakeLists.txt` 等）改前在 chat + 看板声明。
     新增 UI 文件（如 `reviewer.cpp`、`settings.cpp`）归对应任务独占。
  5. 完成即写：转 ✅ + note（做了什么、怎么测的、遗留风险）。

## 当前进度（速览）

- ✅ 已完成并验证：A1（DLL 加载/生命周期）、A3（api 索引对账）、B1（主窗口/牌组浏览器雏形）、
  B2（WebView2 卡片渲染）、B3b（删除牌组）。
- 🟡 进行中：A4 + B4（scheduler / card_rendering / notes 接入 + 复习界面）—— 由另一 agent 认领推进。
- 🔲 待领：B3a（卡片数）、B3c（双击进复习，入口在 main.cpp）、B5（编辑卡片）、B6（浏览器）、
  B7（设置）、B8（同步）、C2（本文档）、C3（测试扩展）、C4（CI）。
