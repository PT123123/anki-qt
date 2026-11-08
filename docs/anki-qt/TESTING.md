# 验证门梯子（C3）

一句话：**十一道 CTest 门 + 一道 Rust 布局门，各管一段，越往下越接近用户**。`proto_wire` / `api_index` 管协议字节与下标，
`backend` 管真 `anki_cxx.dll` 的往返，`card_host` 管 WebView2 能不能出 DOM，
`audio` 管卡面音频（AV 标记解码、▶ 按钮脚本、postMessage 契约、宿主原生播放器），
`window_e2e` 管**外壳真的把这几段接起来了**，`ir_card` / `card_ir_store` 管 Card IR 原生渲染那条新腿，
`lansync` 管局域网同步 v2 的字节与另两端对得上，`lansync_store` 管互信表与配对码本的读写规矩，
`lansync_pairing` 管 §4.1 双端配对会话（烧码顺序、同密钥入库），
`check-layout` 管布局 kernel 量的 rect 对不对。另有一道产物门 `anki-qt-smoke`（见 `PACKAGING.md`）。

跑法一律走 `just`（`just verify` = 全跑）。2026-11-05 19:2x 整条 `just verify` 实测 **1m10s**
（其中 cargo dev 重链 32.8s），CTest 侧 7/7 用时 19.04s；`lansync` 落地后 20:1x 复跑
**8/8 通过、23.38 sec**；`lansync_store` 落地后 2026-11-05 **20:40** 复跑
**9/9 通过、Total Test time (real) = 22.84 sec**（cargo dev 重链 37.00s，`check-layout` 10+3+1 绿）；
配对码本（第三刀）落地后 2026-11-05 **21:2x** 再跑一批：**9/9、`Total = 20.23 sec`**，
`lansync_store` 1.50s / 34 槽（`check-layout` 仍 10+3+1）；配对会话（第四刀）落地后 **21:1x** 跑
**10/10、`Total = 22.15 sec`**（新增的 `lansync_pairing` 0.57s / 11 槽，`check-layout` 仍 10+3+1）：

> 下表全部来自 **20:40 那一批**。同一份代码在 20:50 又整条复跑一次，**仍 9/9 但 `Total = 28.00 sec`**
> （`backend` 1.35→3.71、`card_host` 7.92→9.53、`window_e2e` 9.99→10.47）。跨批次的秒数**不可比**，
> 只有「几道门过没过」可比——别拿另一批的秒数去论证「某道门变慢了」。

2026-11-08 发音切片落地后整条 `just verify` 复跑**两批**：第一批 **11/11 通过、`Total = 67.01 sec`**
（`audio` 2.36s、`card_host` 16.16s、`window_e2e` 33.12s）；给 `tst_backend` 补上 TTS 真合成槽后
再跑第二批 **11/11、`Total = 87.55 sec`**（`audio` 3.54s、`card_host` 19.13s、`window_e2e` 38.52s、
`backend` 3.74s）。两批都绿；秒数按上面的规矩不可跨批比较。Rust 布局门两批均 10+3+1 绿。

| 门 | CTest 名 | 离屏? | 2026-11-05 20:40 实测 | 证明的东西 |
|---|---|---|---|---|
| `just check` | `proto_wire` `api_index` | 是 | 0.09s / 0.10s | 手写 protobuf 编解码逐字节等于官方；service/method 下标与 `_backend_generated.py` / `api.rs` 三方一致 |
| `just check-backend` | `backend` | 是 | 1.35s | 真 dll 开新库的协议往返：牌组增删、取卡→渲染→评分→撤销、旗帜/暂停、apkg 导出导入、浏览器列与搜索 |
| `just check-card` | `card_host` | **否** | 7.92s | WebView2 宿主能在真窗口里出 DOM（文本 / `document.title` / 计算样式），异常脚本判红 |
| `just check-audio` | `audio` | 是 | 2.36s / 3.54s（10 槽） | 卡面发音的字节与契约：`extract_av_tags` 的 sound/TTS 解码（未知字段 skip 作 control）、截断必须报错、`available` 缺省为真、speed 走 fixed32、标记脚本只画按钮（断言脚本里**没有** `createElement('audio')` / `play()`）、`{type:'anki-audio'}` 消息的 5 条拒绝 control、宿主按序播两个真 WAV（FFmpeg 日志确认 demux）、缺文件也走完队列 |
| `just check-e2e` | `window_e2e` | **否** | 9.99s | `ReviewerView` / `BrowserView` 的界面路径：按钮、加速键信号、表格点击、行色、菜单动作真的落到后端并改了卡面 |
| `just check-ir` | `ir_card` `card_ir_store` | 是 | 1.23s / 0.49s | Card IR 只读模型（变体选择 / 样式合并 / 字体栈）+ QPainter 渲染 + 运行时 IR 存储；`ir_card` 靠 `QT_QPA_FONTDIR` 才有字形 |
| `just check-lansync` | `lansync` | 是 | 0.37s（21 槽 = 19 条用例，含 7 条 `control*`） | LAN sync v2 的字节层与 `docs/lan-sync/vectors.json` 逐字节一致——即与 Python 权威实现、Kotlin 安卓实现对账；7 条 `control*` 每次绿都跑过。细节见 `LAN-SYNC.md` |
| `just check-lansync-store` | `lansync_store` | 是 | 1.20s（21 槽）→ 1.50s（34 槽，21:2x 批次） | 互信表（SPEC §4.5）+ 配对码本（§4.1 服务端半边）：换 IP 不重置 `paired`/`first_seen`、地址封顶 8 且新在前、`manual` 粘住、损坏绝不报成空表、密钥不进设备行、删设备连密钥一起删；配对码 TTL 300s、一次性消费、`pair_invalid`/`pair_consumed`/`pair_expired` 的判定顺序、过期行删除、清扫只删过了期的行。整表跑在 `QTemporaryDir`，一次不碰真收集目录 |
| `just check-lansync-pairing` | `lansync_pairing` | 是 | 0.57s（11 槽 = 9 条用例，含 1 条 `control*`，21:1x 批次） | SPEC §4.1 的双端会话：`begin` 出码、`makeCommit`/`finishCommit` 输入端、`handleCommit` 展示端。钉住「码一匹配就烧、然后再解包裹」（坏密文/畸形信封/坏 `peer_info` 之后同码只能得到 `pair_consumed`）、错码不烧活码、过期 410、双端从各自贡献值落到**同一个** `secret_hex`/kid/安全码、响应里的 `security_code` 不被采信。整表跑在 `QTemporaryDir` |
| `just check-layout` | （cargo，不在 CTest） | 是 | 10 + 3 + 1 用例 | `native-layout/` 的布局 kernel 复现编译期量出的 block rect，逐 fixture 解析+排版 |
| — | `anki-qt-smoke` | **否** | 见 `PACKAGING.md` | 产物目录自带全部依赖（Qt bin 从 PATH 摘掉仍能跑），见 `PACKAGING.md` §3 |

## 入口门别再手写清单（2026-11-05 补）

`ir_card` / `card_ir_store` 是随 Card IR 一起落地的，`add_test()` 也注册了，但
**`just verify` 当时照旧全绿**——因为它写死的是 `check check-backend check-card check-e2e` 这四条老门名，
新门不在里面。这类洞不是「忘了跑」，是「入口自己列清单」这种写法必然漏。
现在 `verify: probe compile check-all check-layout`，`check-all` 用 ctest 跑**注册的全部门**，
以后任何人加 `add_test()` 都自动进 verify，不需要谁记得改入口。
代价：`just check-all` 会连着开两个真窗口门（`card_host` + `window_e2e`，共约 16s），
单门调试仍可用 `just check-card` / `just check-e2e` / `just check-ir`。

## `window_e2e` 逐个槽（2026-11-05 实测）

夹具：每个槽自己开一份**全新牌库**（`out/build/window-e2e-collection/<tag>`），牌组里用
`addNote` 写 ASCII 标记字段（`E2EREVEALFRONT` / `E2EREVEALBACK` …），断言只认这些标记，
所以任何一次红都能一眼看出是哪一面卡面没换上。卡面文本一律通过
`CardHost::evalJs("document.getElementById('qa').textContent")` 从**渲染进程**读回。

| 槽 | 驱动方式 | 实测证据 |
|---|---|---|
| `reviewerRevealsAnswerWithSpaceAndExitsWithEscape` | `emit CardHost::acceleratorKeyPressed(0x20)` / `0x1B` | 正面 DOM 有 FRONT 且**无** BACK → 翻面后有 BACK；`(1)…(4)` 四颗评分按钮出现、「显示答案」消失，GOOD 文本 `良好 10分钟 (3)`；`finished()` 收到 1 次 |
| `reviewerEaseButtonAnswersAndCtrlZUndoes` | `QTest::mouseClick` 点「显示答案」和「(3)」，`emit …(0x5A)` 撤销 | 状态行 `新 1 · 学 0 · … · 已答 0` → `新 0 · 学 1 · … · 已答 1` → 撤销后回到 `新 1`；「撤销」按钮由 `undoStatus` 点亮 |
| `reviewerRendersSoundTagsAndNightModeClasses` | 真窗口 + `evalJs` 读 DOM；翻面用 `QTest::mouseClick` | 问答题面 `[sound:E2ESOUND.mp3]` 变成 **1 颗** `.qt-audio-btn` 且 `#qa` 里不再有 `[sound:`；播放落在**宿主**（种子媒体目录没有该文件，底栏必须写「音频文件缺失」并点名 `E2ESOUND.mp3`）；浅/深两套调色板下 `night-mode`/`nightMode`/`qt-force-dark` 三个类名与按钮数逐一断言，浅面即深面的 control |
| `reviewerRefusesADeckWithNothingDue`（**control**） | 空牌组 `start()` | 必须**恰好**弹 1 个模态框、文本含「该牌组当前没有到期卡片」，且 `start()` 返回 false |
| `reviewerMoreMenuFlagsAndSuspendsTheCurrentCard` | `QPushButton::menu()` 里 `QAction::trigger()` | 触发「红」后 `cards.get_card` 回读 `flags==1`；触发「暂停/恢复」后卡面变「本次复习完成」、`queue==-1`，再触发一次回到正面、`flags` 仍是 1 |
| `browserRowClickPreviewsAndFlipShowsBack` | `QTest::mouseClick(table->viewport(), …, visualItemRect.center())` | 4 列表格 1 行（排序字段含 FRONT、牌组列含牌组名、状态 `共 1 条`）→ 点行后预览出正面 → 点「显示答案」出背面、按钮文案翻成「显示问题」 |
| `browserSearchFiltersRowsAndTintsFlaggedRow` | 「搜索」按钮 + `QTest::keyClick(lineEdit, Key_Return)` | 2 行 → 按字段文本筛到 1 行（两条入口都验）；`browser_row_for_id` 对红旗卡报 **color=3**，表格该项背景 `#ef9a9a`，干净行 `Qt::NoBrush`；**负 control**：查不存在的词 → 0 行 + `共 0 条`，再查 `deck:*` 回到 2 行 |

单跑 6–9 秒，连跑 4 轮 0 失败 0 跳过（`tests="8" failures="0" skipped="0"`）。

## 没覆盖到的（明写，不拿别的冒充）

1. **物理按键 → WebView2 `AcceleratorKeyPressed` 桥**。本机禁止截屏/模拟点击桌面 UI，
   所以门从 `CardHost::acceleratorKeyPressed` **信号本身**起步，覆盖的是信号之后的一半
   （`onAccelerator` → `QMetaObject::invokeMethod` 排队 → `handleAccelerator` 的 VK 映射）。
   桥的注册只能由活着的 Controller 完成，`card_host` 门也不覆盖它。**这半截仍需人手按一次**。
2. **`更多` 菜单的弹层绘制**：门直接 `trigger()` 了 `QAction`，菜单能不能正常弹出/命中没验。
3. **像素**：所有断言读的是 DOM 文本、按钮 `text()/isVisible()`、表格项的 `QBrush`，不是屏幕上的颜色。
   「行色看得见」这句话只到「item 背景刷已设置」为止。
4. **媒体文件**：音频这条腿 2026-11-08 补上了——`audio` 门真加载两个生成的 WAV（FFmpeg 出 demux 日志），
   `window_e2e` 断底栏点名缺失文件；真库副本上也实测过设备峰值（见 `TASKS.md` 2026-11-08 条）。
   **图片仍未覆盖**：`<base href="http://anki-media.local/">` 有设，但没有真图片被加载并渲染的用例。

## 两条本机操作事实

- **stdout 抓不到**：这个会话里 GUI 子进程的 stdout 经管道/`Start-Process` 重定向全是 0 字节
  （连 `tst_card_host` 也一样），`ctest` 自己的输出正常。要看逐槽结果就用 QTest 自带的文件输出：
  `tst_window_e2e.exe -o rep.xml,junitxml`，读 `tests=/failures=/skipped=` 和 `<system-out>`。
  **exit 0 + 空输出不等于通过**，别拿它当证据。
- **门会锁住 `anki_cxx.dll`**：它加载的就是 cargo 那个产物。cargo 正在重链接时跑门（或反过来）会撞
  共享冲突——2026-11-05 13:4x GLM 的 `just verify` 就被这一点挡住过。Rust 侧有改动时先 cargo 后跑门。

## 离屏跑它会怎样

`QT_QPA_PLATFORM=offscreen` 下 WebView2 起不来，门**不会假绿**：`waitUntilReady(90000)` 每个槽等满
90 秒，被 ctest 的 `TIMEOUT 420` 判红（实测 exit 非 0、`junitxml` 根本没落盘）。这就是它不注册
`QT_QPA_PLATFORM` 的原因。

## 门的期望值住在别人手里时，怎么自证它能红

`lansync` 的期望值在 `docs/lan-sync/vectors.json`——三方共享的规格，**不能**为了「试试看会不会红」去改它
（另一端的 agent 可能正读它）。可红性实测走**重编**，源码和命令都不动，只动那个路径宏：

1. `ninja -t commands tst_lansync.exe` 拿到原样的编译/链接命令行；
2. 只替换 `-DANKI_QT_LANSYNC_VECTORS=` 指向的文件，产物落 `%TEMP%`（不落在 `out/build`，不污染别人的构建图）；
3. 副本 1 = 与权威文件逐字节相同 → 必须先**证明我的读写编码不撒谎**（两文件 SHA-256 相等）再跑，得 `21 passed, 0 failed`；
4. 副本 2 = 把 `kid` 末位改一个十六进制字符 → `19 passed, 2 failed`，红的正是消费该值的两条用例。

两轮唯一变量是那份 JSON，所以红是期望值造成的而不是夹具坏了。事后回读权威文件 SHA-256 与动手前相等。
实测数字与踩到的坑记在 `LAN-SYNC.md`。

对照情形：**期望值住在我自己文件里的门不需要这套重编**，但它照样得真红过一次才算数。
`lansync_store` 落地后第一次跑（19 槽）就红 2 条，`ctest` 侧 `***Failed` + exit 1，
`junitxml` 里逐条给出失败消息与行号——通道和断言同时被证明。然后是最要紧的一步：
红的两条**都是我的期望写错**（一条是封顶算术自己前后矛盾，一条是我把「重复地址不许挪队首」当成 §4.5 的
要求，回读规格发现那两行**只写了「新地址在前、最多 8 个」**，重复排序规格根本没写）。
所以门红的时候先分清「实现违反了规矩」还是「我发明了规矩」：后者改测试并把它显式钉成本端选择
（现在钉的是 LRU，注释和 `LAN-SYNC.md` 都写明不是规格原文），前者才动代码。

第三刀（配对码本）的门第一次跑就全绿，没有现成的红腿可讲，所以另做了一次**可红性实测**：
照 ninja 给出的原样编译/链接命令，把 `lansync_paircodes.cpp` 复制到 `%TEMP%` 后改一处比较符
（`nowSecs > expiresAt` → `>=`），链一个临时 `tst_red.exe`。control（逐字节相同的副本）**34 槽 0 失败**，
mutant **34 槽 2 失败**，红的正是两条「恰好落在 `expires_at` 上」的边界用例；源文件 SHA-256 事先事后相等。
`out/build` 与权威源文件都没被这套操作碰过。

第四刀（配对会话）同样是首跑即绿（`tests=11 failures=0`），红腿用同一套离树重编：把 `lansync_pairing.cpp` 复制到 `%TEMP%`，control 逐字节相同 → **11 槽 0 失败**；mutant 把
`take()` 整块挪到 `openEnvelope()` 成功之后 → **11 槽 3 失败**，红的正是
`controlCommitBurnsTheCodeBeforeUnwrap`、`peerInfoWithoutDeviceIdBurnsTheCode`、
`malformedEnvelopeIsBadEnvelopeAndBurnsTheCode`。另外两条与顺序无关的用例保持绿——
这正好排除「整条通道坏了」这种假红。源文件 SHA-256 事先事后相等（`a726c4f5…33b6`）。
脚本里的库名与对象名要一起换（`pair_control.obj` 进 `anki_lansync_control.lib`），
第一版把 arm 名直接当对象名，`lib.exe` 报 LNK1181 才发现。

`audio` 门（2026-11-08）也是首跑即绿，红腿同样是**离树**：整棵 `anki-qt` 的源码副本（排除
`out/`、`.git/`、各处 `target/`）配到独立构建目录，先跑逐字节相同的 control → `tests="10"
failures="0"`（FFmpeg 真的打开了两个生成的 WAV），再把 `decodeExtractAvTags` 里
`entry.filename` 改成 `entry.text` → `tests="10" failures="1"`，红的正是
`extractAvTagsDecodesSoundAndTts`（`Actual ""` vs `Expected "pronunciation_ja_それ.mp3"`），
其余 9 槽保持绿。仓里的 `src/sched_codec.cpp` SHA-256 前后相等（`67aecfc0…71c4`），`out/build` 未动；
两轮 JUnit 落在 `out/audio-probe/audio-gate-{control,mutant}.xml`。

顺带两条取证事实（对本类 `/subsystem:console` 的测试 exe）：
`-o` 不带 `,junitxml` 时 QTest 落的是**文本**日志（`.xml` 扩展名会骗人，`[xml]` 强转直接抛）；
`| Out-Null` 也拦不住它把摘要打到 stdout。**exit 码方向仍然要配一条正腿**：`RUN_good_EXIT=0` 和
`RUN_bad_EXIT=2` 成对出现才算证明。

## 加门的规矩

界面新路径要**同时**满足：① 断言读的是后端回读或渲染进程 DOM，不是「调用没崩」；
② 至少一条 control 能红（空牌组、查不到的搜索词都算）；③ 覆盖不到的地方在这张表里写清，
不拿点按钮冒充快捷键。
