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
| 新鲜度 | C++ 侧问 ninja：`ninja -C <build> -n anki-qt anki-qt-smoke` 必须回 `no work to do`；Rust 侧 `anki_cxx.dll` 比 `backend/src/**`+`Cargo.toml` | 有活没干完 / dll 旧 = throw |
| 拷贝 | `anki-qt.exe`、`anki-qt-smoke.exe`、`anki_cxx.dll`、`WebView2Loader.dll`（vendored NuGet SDK 1.0.4314.35 的 x64 那份）、`Qt6Multimedia.dll`（Qt Multimedia 的运行库，2026-11-08 加） | 缺文件即 throw |
| windeployqt | `--release --no-compiler-runtime --no-translations --no-system-d3d-compiler --no-opengl-sw`，两个 exe 各跑一次 | windeployqt 退出码 |
| CRT | 从 `$env:VCToolsRedistDir/x64/Microsoft.VC143.CRT` 拷 10 个 dll 到旁边 | 目录不存在即 throw |
| 清单 | 必须有 `anki_cxx.dll`、`WebView2Loader.dll`、`platforms\qwindows.dll`、`multimedia\*.dll`（2026-11-08 起；实测两个后端 `ffmpegmediaplugin.dll` / `windowsmediaplugin.dll`） | 缺即 throw |
| 冒烟 | 见 §3 | 退出码 / 最后一行 |
| control | 见 §4 | **本该红却没红**才 throw |
| GUI | 见 §5 | 6 秒内退出即 throw |

`--no-compiler-runtime` 是必须的：Qt 6.8 的 windeployqt 默认会把 25 MB 的
`vc_redist.x64.exe` 安装器塞进目录。侧载 CRT dll 才是可移植包该有的做法，加上这条后
**产物从 97.6 MB / 33 个文件降到 73.3 MB / 32 个文件**（19:43 那轮实测 76,836,304 B；
15:29 那轮 76,821,456 B，多的 14,848 B 全在 C++ 那侧——B7 改设置页重链了 `anki-qt.exe`，
`anki_cxx.dll` 前后都是 31,951,872 B，一个字节没变）。
上午记的 76,718,032 B 也是同一处增量，别拿总字节数当 Rust 侧变没变的依据。

Rust 侧那一条是 2026-11-05 补的：`-SkipCargo` 复用共享 target-dir 里现成的 `anki_cxx.dll`，
C++ 却照样重编——`backend/src/api.rs` 在 13:52 加了 B9 的方法索引，dll 还停在 11:51，
**冒烟照样 PASS**（它根本不调那颗方法），发出去的却是新壳配旧桥。所以出包前把
`backend/src/**` + `backend/Cargo.toml` 的最新 mtime 和 dll 比一次，dll 旧就直接 throw。
本轮实测这条会红（在 cmake 之前几十毫秒就退出，exit 1）：

```
anki_cxx.dll (2026/11/5 11:51:12) is older than ...\backend\src\api.rs (2026/11/5 13:52:01)
  - drop -SkipCargo and let cargo rebuild the bridge
```

C++ 侧原来是同一套 mtime 比法（`src/**` 的最新源文件 vs 两个 exe），**它自己假红过一次**：
`src/main.cpp` 不是 `anki-qt-smoke.exe` 的输入，B7 在 18:46 改了 `main.cpp`，ninja 19:30 已经
正确重链完，这道门却判「产物过期」并拒绝出包（`PACKAGE_EXIT=1`）。**门把一次正确的构建判成
失败，比漏判更糟**——人会开始绕过门。现在改成问构建系统本身：`ninja -C <build> -n anki-qt
anki-qt-smoke`（dry run）必须回 `no work to do`；ninja 的依赖图知道每颗 exe 真正的输入
（头文件、生成的 MOC、vendored SDK），所以它能按 target 回答，`tools/` 的改动不会把
`anki-qt.exe` 判旧。control 实测（`touch tools/smoke_main.cpp` 之后）：

```
ninja -C out/build-rel -n anki-qt-smoke   →  [1/4] Automatic MOC … [4/4] Linking … anki-qt-smoke.exe   （throw）
ninja -C out/build-rel -n anki-qt          →  ninja: no work to do.                                      （放行）
```

改完这一版**自己又假红了一次**（19:38，`PACKAGE_EXIT=1`，报错正文里明明白白带着
`ninja: no work to do`）：PS 里 `-notmatch` 左边是数组时是**筛选器**不是布尔，那句永远存在的
`ninja: Entering directory` 让 `if` 恒真。判定「输出里有没有某行」要先 `$lines -join "`n"`
压成标量再匹配。19:43 那轮两种输入都验过（当前树放行 / 假想的待建输出 throw），
整链 `PACKAGE_EXIT=0`。

## 3. 产物冒烟（`tools/smoke_main.cpp`）

专门为「已经打好的目录」写的控制台程序，一次一行日志，只有走到 `PASS` 才返回 0：

1. `anki_cxx.dll` **只从 exe 自己的目录**解析（不写死编译期绝对路径）→ `buildhash`。
2. 在 `ANKI_QT_SMOKE_DIR`（默认 `%TEMP%\anki-qt-smoke-<pid>`）开一个**全新库**，绝不动真数据。
3. `deckNames` 非空 → `addDeck("出包冒烟-<epoch>")` → 再列一次确认在（牌组往返）。
4. 真开一个 `CardHost` 窗口（WebView2 起不来就直接红），`setHtml` 后用 `evalJs` 回读 DOM，
   在 C++ 侧和 `"出包卡面"` **逐字符比对**，日志只打 ASCII（`card dom ok (6 chars)`）——
   控制台多半不是 UTF-8，打中文会变成一串 `?`，看着像证据其实什么都不是。
5. 卡面音频：在 smoke 目录写一个 120ms 的 WAV，用 `QMediaPlayer` 真加载，必须走到
   `LoadedMedia`/`BufferedMedia`/`EndOfMedia`；`InvalidMedia`/`NoMedia` 判 `FAIL[audio]`。
   这一步**不需要声卡**（只 demux），但缺 `multimedia\` 时一定红——卡片能画、就是不出声，正是要拦的形态。
6. `shutdown()` → `PASS`。

退出码分段：2=加载 dll、3=开库/牌组、4=WebView2/渲染、5=卡面音频。

最近一次实测（Release，2026-11-08 出包，**40 个文件 / 92.7 MB**；比没有多媒体时多 8 个文件、
约 19 MB，`multimedia\` 下是 `ffmpegmediaplugin.dll` + `windowsmediaplugin.dll`）：

```
buildhash 2ef2f7ca
decks 1
deck round-trip ok id=...
card dom ok (6 chars)
multimedia ok (status 2)
PASS
```

stderr 里同时有 FFmpeg 的 `Input #0, wav, from '...\smoke-audio.wav'`（0.12s / 8000Hz / mono），
这行是 demux 真的发生的证据，不靠「状态看着对」。

`buildhash` 是 rslib 自己带出来的串，**跟新鲜度无关**：15:29 那次 cargo 重链了
`anki_cxx.dll`（11:51 → 15:29:43），19:43 这次又重链了一遍（→ 19:43:12），这一行两次都印
`2ef2f7ca`。所以「桥是不是本轮的」只能靠 §2 那条 mtime 门，不能拿 buildhash 当证据。

## 4. Control：证明这道门会红

冒烟之后，把产物整目录复制到 `%TEMP%`，逐个删掉一个文件再跑同一个 exe（同样摘掉 Qt 的 PATH）：

| 删掉 | 实测结果（19:43 那轮原样复现） |
|---|---|
| `anki_cxx.dll` | exit **2**，`FAIL[load] ... Cannot load library ...` |
| `platforms\qwindows.dll` | exit **-1073740791**（`0xC0000409`，Qt 找不到平台插件后 fastfail），最后一行**空** |
| `multimedia\`（整目录移走，2026-11-08 加） | exit **5**，`FAIL[audio] multimedia backend did not load the probe wav (status 0)` |

两个都必须非 0，否则脚本 throw。第二行「最后一行为空」是**预期**而不是缺陷：fastfail 之前
进程没机会写字节，而且 GUI 子进程重定向的 stdout 本来就恒 0 字节——所以这道门认的是退出码，
不是「日志里有 FAIL 字样」。**19:43 那轮 `%TEMP%` 里连 `anki-qt-control-*` 目录都没留**（跑完即删）。

第三条（2026-11-08）走的是**先绿后红**：同一个复制目录先跑一次拿到 `multimedia ok (status 2)`，
再把 `multimedia\` 用 `Move-Item` 挪到 `%TEMP%\anki-qt-mm-<ts>`，重跑必须非 0；跑完移回。
它不是「删文件」而是「换掉整条音频后端」，因为缺的可能是任意一个插件 dll。

## 5. 真 GUI 存活

`anki-qt.exe` 是 WIN32 程序、还要 style/icon/image 插件，和 smoke 链接的不是同一条路径，
所以额外起一次：PATH 摘掉 Qt bin、`ANKI_QT_COL_DIR` 指向 `%TEMP` 里的一次性目录（**绝不写真库**），
6 秒后断言进程没退出，然后**按 PID** 杀掉并清理临时目录。实测（19:43 / 19:45 那轮，产物目录 / 安装位置各一次）：

```
anki-qt.exe alive after 6s (pid 97924)     # 产物目录
anki-qt.exe alive after 6s (pid 99128)     # 安装位置
```

跑完机器上不留本轮链起的 `anki-qt` 进程，也不留引用本产物目录的 `msedgewebview2.exe`。
**但「机器上 `anki*` 进程数为 0」这句话在共享工作树里不成立，别拿它当门**：19:47 查的时候树上有
一个 `anki-qt-smoke`（pid 82084，19:44:51 起，CPU 0s，`ExecutablePath` 已读不出=映像被后来的构建换掉）
和一个 19:44:29 起的 `cargo.exe`，都不是我这轮的——**判据是配对**：`Invoke-AnkiSmoke` 每次起跑都会先
生成 `%TEMP%\anki-qt-smoke-<ts>` 并落一对 `.log`，我这轮 5 次起跑的 ts 是 19:43:19 / 19:43:23 /
19:43:24 / 19:45:31 / 19:45:36，19:44:51 没有对应的一对，所以它是并发写者的。
**按 PID 处理、绝不按镜像名 `taskkill /IM`**（会打死别人正在跑的门）。

冒烟自己写的那份一次性库（`%TEMP%\anki-qt-smoke-<ts>`）也在 `Invoke-AnkiSmoke` 里跑完就删——
以前只删**上一次**的，一条链跑三到五次就留三五份（每份 0.1 MB，无限增长）。留下的只有每次跑的一对小
日志（`anki-qt-smoke-<ts>.log` / `.log.err`，几 KB 的取证文本），那是**证据**本身，不删。
15:36 带这条清理整链重跑：`PASS` → 两条 control 照旧红（exit 2 / `0xC0000409`）→
`anki-qt.exe alive after 6s (pid 85040)`，跑完 `%TEMP%` 里 `anki-qt-smoke-*` 目录数 **0**
（改之前同样的链会留 3 份）。重跑出来的 `out/dist` 与 15:32 那个 zip **逐文件 SHA-256 再对一遍：
32/32、mismatch=0**，归档证明仍然对应当前树。
19:43 那轮（package + install 全链）冒烟一共起 **5** 次：产物目录 1 次、两条 control 2 次、解压件 1 次、
安装位 1 次——`%TEMP%` 里 `anki-qt-smoke-<ts>` 目录仍是 **0**，只剩 5 对小日志（几 KB 文本）。
这条门数的是**目录**数，glob `anki-qt-smoke-*` 会连 `.log` 一起匹配进来，别拿总条数当残留数。

## 6. 目标机要求

- **WebView2 运行时**（Evergreen，Win11 自带；`evalJs` 走 `ICoreWebView2_21`，运行时过旧会明确报
  「WebView2 运行时过旧，缺少 ICoreWebView2_21」）。这是产物里唯一不带上的系统依赖。
- Qt 6.8.3 / VC143 CRT 全部侧载在 exe 旁边，不需要装 Qt、不需要 `vc_redist`。
- **卡面音频**不需要额外安装：声音由 Qt Multimedia 自带的 FFmpeg 后端解码（`multimedia\` 已侧载），
  TTS 用系统自带的 Windows 语音（WinRT `SpeechSynthesizer`，Win11 自带中英文语音）；
  机器上没有对应语种的语音时底栏会直说，不会静默。
- 不需要 Python、不需要 cargo、不需要开发者 shell。

## 7. 归档与装机（`just install` → `scripts/install.ps1`）

C5 出的是**目录**，这一步把它变成能搬走的**归档**，并证明归档够用：

| 步 | 断言 | 实测（2026-11-08 14:01，发音切片出包后） |
|---|---|---|
| 命名 | `anki-qt-<git short>-<dirty 可选>-<yyyyMMdd-HHmm>.zip` | `anki-qt-6282f8b-dirty-20261108-1404.zip`（commit `6282f8b`；dirty 来自另一位 agent 在共享树里未提交的 `docs/native-card-render/TASKS.md`） |
| 打包 | 整个目录进压缩包根 `anki-qt/`（解开不散落一地 DLL） | **37.6 MB**（92.7 MB → 37.6 MB；上次无多媒体时 29.0 MB） |
| 校验和 | 同目录写 `<zip>.sha256` | `4B52D3E209B7915C…353693` |
| 完整性 | 解到 `%TEMP%` 后**逐文件 SHA-256 对账**，文件数也要相等 | **40 个文件**全部一致，解出 92.7 MB |
| 够用性 | 从**解压出来的那份**跑 `anki-qt-smoke.exe`（PATH 摘掉 Qt bin） | `PASS`（含 `multimedia ok (status 2)`） |
| 装机 | 旧副本 `Move-Item` 到同级 `.quarantine-anki-qt-<ts>`（**不删**），再拷进 `-Target` | 14:01 目标位为空、直接装；14:05 提交后复装，旧副本移到 `.quarantine-anki-qt-20261108140515` |
| 装机后 | 从**安装位置**再跑一遍冒烟 + GUI 6 秒存活 | `smoke PASS` / `anki-qt.exe alive after 6s (pid 152032)` |

`-Target` 默认 `%LOCALAPPDATA%\Programs\anki-qt`；`just install -SkipInstall` 只归档 + 校验，不写任何目录。
2026-11-08 用户点头 deploy，本轮**装进了默认位置**（`%LOCALAPPDATA%\Programs\anki-qt`）；
此前的演练轮只装 `-Target %TEMP%` 的同一条码路。
不写注册表、不建开始菜单快捷方式，卸载 = 删那个目录。脚本本身不构建：没有 `out/dist/anki-qt` 直接 throw，
先 `just package` 再 `just install`。

三段起跑逻辑（摘 PATH 起冒烟、读日志最后一行、GUI 存活）收在 `scripts/smoke-lib.ps1`，
`package.ps1` 与 `install.ps1` 都 dot-source 它——同一份取证码路，两处门共用。

## 8. 已知没做的

- 没有安装包（MSI/NSIS）、没有代码签名——归档是 zip，装机就是「把目录拷到 `-Target`」。
- 「换台机器能跑」目前靠**同机改写目录 + 把 Qt 的 bin 从 PATH 摘掉**来证明，没在第二台物理机上跑过。
- 没有把 `just verify` 那十道 CTest 门（`proto_wire`/`api_index`/`backend`/`card_host`/`ir_card`/
  `card_ir_store`/`window_e2e`/`lansync`/`lansync_store`/`lansync_pairing`，另加 Rust 的 `check-layout`）
  并进 package：它们验证的是源码树，出包门验证的是产物目录，两件事各管各的。
- B8 的 `anki_lansync`（`src/lansync.cpp` + `src/lansync_store.cpp` + `src/lansync_paircodes.cpp` +
  `src/lansync_pairing.cpp`，见 `LAN-SYNC.md`）目前**只有 `tst_lansync` / `tst_lansync_store` /
  `tst_lansync_pairing` 三个测试程序链它**，
  `anki-qt.exe` 里没有这条代码，所以 dist 的文件数与字节数都没动。它依赖的 `bcrypt.dll` 是系统 DLL
  （`bcrypt.lib` 只是导入库），将来接进界面也**不需要往 dist 里塞新 dll**——这点是刻意的：
  协议核心用 Windows CNG + Qt 自带的 HMAC/SHA，没有引入 OpenSSL。
- 互信表与配对码本选 JSON 侧车（`trust.json` / `pair_codes.json`）而不是 SPEC §7 给桌面写的 SQLite，
  除了「介质不是跨端契约」这个理由，也顺带让 dist 不必多带一枚 `QtSql` +
  `plugins/sqldrivers/qsqlite.dll`（出包多一个文件就多一次「别人机器上起不起来」的赌注）。
  代价写进 `LAN-SYNC.md`：**cppqt6 读不了 PyQt6 那份 `sync.db`**，两边的配对历史与活码各存各的；
  要统一介质得先定口径。

- PS 5.1 的几个坑已经写死在脚本注释里：`-DVAR=value` 必须 splat（否则 cmake 收到字面量
  `$Qt`）、`Start-Process -RedirectStandardOutput` 会把换行改成 CRLF（所以判 `PASS` 用
  「最后一个非空行」而不是 `(?m)^PASS$`）、脚本本体保持 ASCII + CRLF。
