# 出包、产物冒烟与归档装机（C5 / C6）

一句话：`just package` 把 Release 构建装进 `out/dist/anki-qt/`，然后**从那个目录里**跑
`anki-qt-smoke.exe`（把 Qt 的 `bin` 从 PATH 上摘掉）——少一个 DLL 或插件就当场红；
`just install` 再把它压成带 sha256 的 zip，逐文件对账后从**解压出来的那份**起跑。

## 1. 入口

```powershell
just package                 # 全量：cargo release → cmake Release → 装配 → 冒烟 → 两条 control → GUI 存活
just package -SkipCargo      # 后端 dll 已现成时跳过 cargo（release 链接约 1m15s）；backend/src 有改动就 refuse
just package -SkipSmoke      # 只出包，不跑产物验证
just install                 # 归档 zip + sha256 → 逐文件对账 → 解压件起跑 → 装到 %LOCALAPPDATA%\Programs\anki-qt
just install -SkipInstall    # 只归档 + 校验，不往任何目录装
just install -Target D:\tmp\anki-qt   # 同一条码路，装到别处（本轮就是这么验的，没动默认位置）
```

`just package` 先进 `Launch-VsDevShell.ps1 -Arch amd64`（要 `cl.exe` 和 `VCToolsRedistDir`），
再调 `scripts/package.ps1`。脚本参数：`-Build`（默认 `out/build-rel`）、`-Dist`（默认
`out/dist/anki-qt`）、`-Qt`（默认 `C:/Qt/6.8.3/msvc2022_64`）、`-Backend`（`release`/`debug`）。
`just install` 不进开发者 shell、也不构建——没有 `out/dist/anki-qt` 就 throw，让你先 `just package`。


构建目录用**独立的 `out/build-rel`**，不碰日常 `out/build`（Debug），也不碰别人正在增量编译的那棵树。

## 2. 装配链（`scripts/package.ps1`）

| 步 | 做什么 | 失败即红 |
|---|---|---|
| cargo | `cargo build --release`（`backend/`，target-dir 与 `anki-desktop/out/rust` 共用） | cargo 退出码 |
| configure | Ninja + `CMAKE_BUILD_TYPE=Release` + `CMAKE_PREFIX_PATH` | cmake 退出码 |
| build | `--target anki-qt anki-qt-smoke` | cmake 退出码 |
| 新鲜度 | **每个 exe 只跟真正进它的那批源文件比 mtime**（`src/**`+`CMakeLists.txt`，smoke 再加 `tools/**`）；`anki_cxx.dll` 再单比 `backend/src/**`+`Cargo.toml` | 旧产物 = throw |
| 拷贝 | `anki-qt.exe`、`anki-qt-smoke.exe`、`anki_cxx.dll`、`WebView2Loader.dll`（vendored NuGet SDK 1.0.4314.35 的 x64 那份） | 缺文件即 throw |
| windeployqt | `--release --no-compiler-runtime --no-translations --no-system-d3d-compiler --no-opengl-sw`，两个 exe 各跑一次 | windeployqt 退出码 |
| CRT | 从 `$env:VCToolsRedistDir/x64/Microsoft.VC143.CRT` 拷 10 个 dll 到旁边 | 目录不存在即 throw |
| 清单 | 必须有 `anki_cxx.dll`、`WebView2Loader.dll`、`platforms\qwindows.dll` | 缺即 throw |
| 冒烟 | 见 §3 | 退出码 / 最后一行 |
| control | 见 §4 | **本该红却没红**才 throw |
| GUI | 见 §5 | 6 秒内退出即 throw |

`--no-compiler-runtime` 是必须的：Qt 6.8 的 windeployqt 默认会把 25 MB 的
`vc_redist.x64.exe` 安装器塞进目录。侧载 CRT dll 才是可移植包该有的做法，加上这条后
**产物从 97.6 MB / 33 个文件降到 73.3 MB / 32 个文件**（15:29 那轮实测 76,821,456 B；
上午记的 76,718,032 B 差 101 KB，增量出在 C++ 那侧——`anki_cxx.dll` 前后都是 31,951,872 B，一个字节没变）。

Rust 侧那一条是 2026-11-05 补的：`-SkipCargo` 复用共享 target-dir 里现成的 `anki_cxx.dll`，
C++ 却照样重编——`backend/src/api.rs` 在 13:52 加了 B9 的方法索引，dll 还停在 11:51，
**冒烟照样 PASS**（它根本不调那颗方法），发出去的却是新壳配旧桥。所以出包前把
`backend/src/**` + `backend/Cargo.toml` 的最新 mtime 和 dll 比一次，dll 旧就直接 throw。
本轮实测这条会红（在 cmake 之前几十毫秒就退出，exit 1）：

```
anki_cxx.dll (2026/11/5 11:51:12) is older than ...\backend\src\api.rs (2026/11/5 13:52:01)
  - drop -SkipCargo and let cargo rebuild the bridge
```

## 3. 产物冒烟（`tools/smoke_main.cpp`）

专门为「已经打好的目录」写的控制台程序，一次一行日志，只有走到 `PASS` 才返回 0：

1. `anki_cxx.dll` **只从 exe 自己的目录**解析（不写死编译期绝对路径）→ `buildhash`。
2. 在 `ANKI_QT_SMOKE_DIR`（默认 `%TEMP%\anki-qt-smoke-<pid>`）开一个**全新库**，绝不动真数据。
3. `deckNames` 非空 → `addDeck("出包冒烟-<epoch>")` → 再列一次确认在（牌组往返）。
4. 真开一个 `CardHost` 窗口（WebView2 起不来就直接红），`setHtml` 后用 `evalJs` 回读 DOM，
   在 C++ 侧和 `"出包卡面"` **逐字符比对**，日志只打 ASCII（`card dom ok (6 chars)`）——
   控制台多半不是 UTF-8，打中文会变成一串 `?`，看着像证据其实什么都不是。
5. `shutdown()` → `PASS`。

退出码分段：2=加载 dll、3=开库/牌组、4=WebView2/渲染。

最近一次实测（Release，2026-11-05 15:29 全量出包，`anki_cxx.dll` 31,203 KB）：

```
buildhash 2ef2f7ca
decks 1
deck round-trip ok id=1793863792668
card dom ok (6 chars)
PASS
```

`buildhash` 是 rslib 自己带出来的串，**跟新鲜度无关**：15:29 那次 cargo 重链了
`anki_cxx.dll`（11:51 → 15:29:43），这一行照旧印 `2ef2f7ca`。所以「桥是不是本轮的」只能靠
§2 那条 mtime 门，不能拿 buildhash 当证据。

## 4. Control：证明这道门会红

冒烟之后，把产物整目录复制到 `%TEMP%`，逐个删掉一个文件再跑同一个 exe（同样摘掉 Qt 的 PATH）：

| 删掉 | 实测结果 |
|---|---|
| `anki_cxx.dll` | exit **2**，`FAIL[load] ... Cannot load library ...` |
| `platforms\qwindows.dll` | exit **-1073740791**（`0xC0000409`，Qt 找不到平台插件后 fastfail） |

两个都必须非 0，否则脚本 throw。跑完删掉临时目录。

## 5. 真 GUI 存活

`anki-qt.exe` 是 WIN32 程序、还要 style/icon/image 插件，和 smoke 链接的不是同一条路径，
所以额外起一次：PATH 摘掉 Qt bin、`ANKI_QT_COL_DIR` 指向 `%TEMP` 里的一次性目录（**绝不写真库**），
6 秒后断言进程没退出，然后**按 PID** 杀掉并清理临时目录。实测（15:29 那轮，产物目录 / 安装位置各一次）：

```
anki-qt.exe alive after 6s (pid 81336)
anki-qt.exe alive after 6s (pid 83028)
```

跑完机器上不留 `anki-qt` 相关进程，也不留引用本产物目录的 `msedgewebview2.exe`。
冒烟自己写的那份一次性库（`%TEMP%\anki-qt-smoke-<ts>`）也在 `Invoke-AnkiSmoke` 里跑完就删——
以前只删**上一次**的，一条链跑三到五次就留三五份（每份 0.1 MB，无限增长）。留下的只有每次跑的一对小
日志（`anki-qt-smoke-<ts>.log` / `.log.err`，几 KB 的取证文本），那是**证据**本身，不删。
15:36 带这条清理整链重跑：`PASS` → 两条 control 照旧红（exit 2 / `0xC0000409`）→
`anki-qt.exe alive after 6s (pid 85040)`，跑完 `%TEMP%` 里 `anki-qt-smoke-*` 目录数 **0**
（改之前同样的链会留 3 份）。重跑出来的 `out/dist` 与 15:32 那个 zip **逐文件 SHA-256 再对一遍：
32/32、mismatch=0**，归档证明仍然对应当前树。

## 6. 目标机要求

- **WebView2 运行时**（Evergreen，Win11 自带；`evalJs` 走 `ICoreWebView2_21`，运行时过旧会明确报
  「WebView2 运行时过旧，缺少 ICoreWebView2_21」）。这是产物里唯一不带上的系统依赖。
- Qt 6.8.3 / VC143 CRT 全部侧载在 exe 旁边，不需要装 Qt、不需要 `vc_redist`。
- 不需要 Python、不需要 cargo、不需要开发者 shell。

## 7. 归档与装机（`just install` → `scripts/install.ps1`）

C5 出的是**目录**，这一步把它变成能搬走的**归档**，并证明归档够用：

| 步 | 断言 | 实测（2026-11-05 15:32，全量出包后） |
|---|---|---|
| 命名 | `anki-qt-<git short>-<dirty 可选>-<yyyyMMdd-HHmm>.zip` | `anki-qt-bef1679-dirty-20261105-1532.zip` |
| 打包 | 整个目录进压缩包根 `anki-qt/`（解开不散落一地 DLL） | 30,432,461 B = **29.0 MB**（73.3 MB → 29.0 MB） |
| 校验和 | 同目录写 `<zip>.sha256` | `9CFC6FCC863D38D6…3E0B`；13:20 那轮连压三次内容相同 → 哈希相同 |
| 完整性 | 解到 `%TEMP%` 后**逐文件 SHA-256 对账**，文件数也要相等 | 32 个文件全部一致，解出 73.3 MB |
| 够用性 | 从**解压出来的那份**跑 `anki-qt-smoke.exe`（PATH 摘掉 Qt bin） | `PASS` |
| 装机 | 旧副本 `Move-Item` 到同级 `.quarantine-anki-qt-<ts>`（**不删**），再拷进 `-Target` | 两条都走过：13:20 那轮先隔离再装，15:32 这轮目标位空着、直接装 |
| 装机后 | 从**安装位置**再跑一遍冒烟 + GUI 6 秒存活 | `smoke PASS` / `anki-qt.exe alive after 6s (pid 83028)` |

`-Target` 默认 `%LOCALAPPDATA%\Programs\anki-qt`；`just install -SkipInstall` 只归档 + 校验，不写任何目录。
本轮**没有往默认真机位置装**（装机要用户点头），跑的是 `-Target` 指到 `%TEMP%` 的同一条码路。
不写注册表、不建开始菜单快捷方式，卸载 = 删那个目录。脚本本身不构建：没有 `out/dist/anki-qt` 直接 throw，
先 `just package` 再 `just install`。

三段起跑逻辑（摘 PATH 起冒烟、读日志最后一行、GUI 存活）收在 `scripts/smoke-lib.ps1`，
`package.ps1` 与 `install.ps1` 都 dot-source 它——同一份取证码路，两处门共用。

## 8. 已知没做的

- 没有安装包（MSI/NSIS）、没有代码签名——归档是 zip，装机就是「把目录拷到 `-Target`」。
- 「换台机器能跑」目前靠**同机改写目录 + 把 Qt 的 bin 从 PATH 摘掉**来证明，没在第二台物理机上跑过。
- 没有把 `just verify` 那五道门（`proto_wire`/`api_index`/`backend`/`card_host`/`window_e2e`）并进 package：
  它们验证的是源码树，出包门验证的是产物目录，两件事各管各的。

- PS 5.1 的几个坑已经写死在脚本注释里：`-DVAR=value` 必须 splat（否则 cmake 收到字面量
  `$Qt`）、`Start-Process -RedirectStandardOutput` 会把换行改成 CRLF（所以判 `PASS` 用
  「最后一个非空行」而不是 `(?m)^PASS$`）、脚本本体保持 ASCII + CRLF。
