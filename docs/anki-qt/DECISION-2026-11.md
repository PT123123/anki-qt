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

同时保留的底线（`DECISION-2026-09.md` §2.2，仍然成立）：
**卡片正反面内容必须 webview 级渲染**（任意用户 HTML/CSS/JS/KaTeX/媒体），
所以 WebView2 在架构里不是可选项，是卡片区的硬要求。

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
