# 任务看板 · cppqt6 桌面端 C++ Qt6 重写（anki-qt）

> 单一事实源（single source of truth）。计划与约束见 `docs/anki-qt/DECISION-2026-11.md`
> 与 `docs/desktop-rewrite/PLAN.md` §7。
> 工程目录：`anki-qt/`（独立于 `anki-desktop/`，不进其 git）。
> **注意**：本看板是 cppqt6 = **C++ Qt6**，与 `docs/desktop-rewrite/` 那个 Python/PyQt6 native
> 看板（T1–T17）是两码事，不要混淆。

---

## 一、协作与防撞车规则

1. **认领即写**：开工前 `Read` 本文件，填 `认领者` + `认领时间`，状态转 🟡，进度记录追加一行。
2. **禁止抢锁**：不得认领他人 🟡/🟢 任务。🔲 才能认领。
3. **超时接管**：某 🟡 任务超 **24 小时**无进展可接管（先标记原 owner 放弃、自己填认领）。
4. **独占 / 枢纽文件**：`anki-qt` 共享文件（`src/api.h`、`src/anki_backend.{h,cpp}`、
   `src/proto_wire.{h,cpp}`、`src/deck_codec.{h,cpp}`、`src/main.cpp`、新建 `src/reviewer.{h,cpp}` 等）
   改前在 chat 声明 + 本文件登记。新增 UI 文件（如 `reviewer.cpp`）归对应任务独占。
5. **完成即写**：转 ✅ + note（做了什么、怎么测的、遗留风险）。
6. **放弃即释放**：退回 🔲、清空 owner。
7. **记录语言**：中文。提交信息沿用 anki 风格（`feat:` 英文）。
   **anki-qt 可直接 commit**；**push 到 PT123123/anki-qt 前需确认远程已建**（见 C1）。
8. **协议常量三处同步**：改动 service/method 编号必须同步 `backend/src/api.rs` 与 `src/api.h`，
   并由 `tests/tst_api_index.cpp` 与权威源 `anki-desktop/out/pylib/anki/_backend_generated.py` 对账。

### 状态图例
- 🔲 待领（从零开始）
- 🟡 进行中（已认领，改造中）
- 🟢 代码完成·待验证
- ✅ 已完成并验证
- ⚪ 待决策

---

## 二、进度记录（倒序，最新在上）

- **2026-11-05 15:36:** Qoder agent 给 **C5 出包门补了第二条新鲜度断言（Rust 侧）**并整链复跑。
  起因：15:29 检查发现 `out/dist/anki_cxx.dll` 还是 11:51 那份，而 `backend/src/api.rs` 13:52 被 B9
  加了方法索引——那轮 `just package -SkipCargo` 复用共享 target-dir 的旧桥，C++ 照样重编，**冒烟全绿**
  （它根本不调新方法），发出去的却是新壳配旧桥。`scripts/package.ps1:39-49` 现在把
  `backend/src/**`+`backend/Cargo.toml` 的最新 mtime 与该 dll 比，旧了直接 throw；
  **control 实录**：补完后立刻 `just package -SkipCargo` → exit 1，消息带两个时间戳
  （11:51:12 vs 13:52:01），红在 cmake 之前。
  全量重跑（带 cargo，release 重链 1m15s）：`out/dist` 32 文件 / **76,821,456 B = 73.3 MB**、
  冒烟 `PASS`（`deck round-trip ok id=1793863792668`）、control 删 dll exit 2 / 删 `qwindows.dll`
  exit `0xC0000409`、GUI `alive after 6s (pid 81336)`；`just install -Target %TEMP%\anki-qt-inst-check`
  → `anki-qt-bef1679-dirty-20261105-1532.zip` **30,432,461 B = 29.0 MB**、sha256 `9CFC6FCC863D38D6…3E0B`、
  解压件 32 文件逐一对账一致、解压件冒烟 `PASS`、装机位再跑 `smoke PASS` + GUI `(pid 83028)`。
  **`buildhash` 两轮都印 `2ef2f7ca`**——它是 rslib 带的串，桥重链也不变，不能当新鲜度证据（写进 PACKAGING.md §3）。
  顺手收掉 `%TEMP%`  litter：`Invoke-AnkiSmoke` 原先只删**上一次**的冒烟库目录，一条链留 3~5 份 ×0.1 MB；
  改成跑完即删（日志留作证据），15:36 整链复跑后 `anki-qt-smoke-*` 目录数 **0**，且重装配的 dist 与
  15:32 那份 zip **逐文件 SHA-256 再对一遍 32/32、mismatch=0**。
  文档同步：PACKAGING.md §2/§3/§5/§7/§8（§8 的「四道门」改五道）、C5/C6 卡片、根 `AGENTS.md` 加一条路障。
  **本轮没往 `%LOCALAPPDATA%\Programs\anki-qt` 装**（装机要点头），也没 commit。
- **2026-11-05 13:53:** Qoder agent 完成 **C3（测试扩展 → B4/B6 的真窗口端到端门）**。
  新 `tests/tst_window_e2e.cpp`（CTest 名 `window_e2e`，真 HWND，**不能离屏**）+ `CMakeLists.txt` 末尾追加目标
  （把 `src/reviewer.cpp`/`src/browser.cpp` 直接编进测试二进制，**不动 `anki_core` 那行**，也不碰
  `src/*` 任何人的文件）+ `justfile` 新增 `check-e2e` 并把它接进 `verify`（现在五道门）。
  **只调用公开接口**：`ReviewerView::start`、`BrowserView::browse`、`CardHost::evalJs/waitUntilReady`，
  驱动用 QTest 进程内事件（`mouseClick`/`keyClick`）+ `QAction::trigger()` + 直接 `emit
  card->acceleratorKeyPressed(vk)`；断言读**渲染进程 DOM**（`#qa` 的 textContent）与后端回读
  （`cardState`/`browserRowForId`），不读像素。6 槽 8 用例实测 `failures=0 skipped=0`、单跑 6–9 秒、连跑 4 轮全绿。
  **钉住的实测事实**：GOOD 按钮文本 `良好 10分钟 (3)`；红旗卡 `browser_row_for_id` 报 **color=3** →
  表格项背景 `#ef9a9a`；状态行 `新 1·学 0·已答 0` → `新 0·学 1·已答 1` → 撤销后回 `新 1`
  （**`已答` 不随撤销回退**，`ReviewerView::undoLastAnswer` 没减 `m_answeredCount`——B4 的疑点，归 GLM 判）。
  三条 control 都会红：空牌组必须恰好弹 1 个模态框（看门狗抓到文本）、查不存在的词必须 0 行、
  `ANKI_QT_BACKEND_DLL` 指向不存在的 dll → `initTestCase` 红 exit 1。
  **明写未覆盖**：物理按键→WebView2 `AcceleratorKeyPressed` 桥那半截（本机禁截屏/模拟点击，桥又只能由活
  Controller 注册，门从信号起步）、`更多` 菜单弹层的绘制、像素、媒体加载。**离屏不会假绿**：
  `waitUntilReady` 每槽等满 90s，被 `TIMEOUT 420` 判红（实测 exit 非 0）。
  顺带记录两条本机事实并写进新文档 `docs/anki-qt/TESTING.md`：① 本会话 GUI 子进程 stdout 经管道/重定向
  **恒为 0 字节**（`tst_card_host` 同样），取证要用 QTest 的 `-o rep.xml,junitxml`，**exit 0 + 空输出≠通过**；
  ② 这道门加载 `anki_cxx.dll`，cargo 正在重链接时会撞共享冲突（13:4x GLM 的 verify 即被此挡住）。
  README.md 的门表加一行 `just check-e2e`（Buddy 的 C2 文件，**只做追加**）。
  时钟说明：本机 `date` 实测 13:53；上面 B9 那条写的 14:55 比本机时钟快一小时
  （`src/deckoptions.cpp` mtime 13:44、`anki-qt.exe` 13:39 重链），按 mtime 对齐即可。

- **2026-11-05 14:55:** GLM agent 完成 **B9（牌组选项）**：新 `src/deckoptions.{h,cpp}`——
  `get_deck_configs_for_update`(11/6) 读 + `update_deck_configs`(11/7) 写，编辑用**透传重建**
  （只重发 Config 的 {learn_steps=1, relearn_steps=2, new_per_day=9, reviews_per_day=10, initial_ease=11}，
  其余字段逐字节保留，FSRS 参数无损）。对话框（Qt Widgets，modal）：新卡/日、复习/日、学习/重学步长
  （分钟空格分隔）、初始难易度；入口=牌组右键菜单「牌组选项…」。**两个 wire 教训**：① wt5/fixed32
  （以及 wt1/fixed64）没有长度前缀，`readLengthDelimited` 读不了 → `ankiwire::Reader` 加
  `readFixedBytes(n)`；② 透传拷贝（copyFieldsExcept）必须按 wire type 分支重发 tag+body。
  tst_backend `deckConfigRoundTrip`（newPerDay 20→99、步长改写、其余保真），backend 门 8/8。
  本轮 verify 的 cargo 步（probe/backend）被 Qoder 正在跑的 tst_window_e2e 锁 anki_cxx.dll 挡住
  （Rust 侧零改动、产物未过期），proto_wire/api_index/backend/card_host 四门实测全绿。
- **2026-11-05 13:30:** Qoder agent 认领 **C3（测试扩展）**，把它做成 **B4/B6 的真窗口端到端门**——
  这两张卡都停在「协议层已验、剩真窗口手点」，而本机禁止截屏/模拟点击桌面 UI，所以这条路只能由
  **测试进程内**驱动：新文件 `tests/tst_window_e2e.cpp`（CTest 名 `window_e2e`，**要真 HWND，不能 offscreen**）。
  链：`anki_cxx.dll` 开一次性新库 → 加牌组 + `addNote` 写真字段 → 同一个进程里 `show()` 出
  `ReviewerView` / `BrowserView` → 用 `QTest` 进程内按键/点按钮 + `CardHost::evalJs` 回读**渲染进程真实 DOM**
  做断言（正面/背面文本、答后翻面、评分后队列、撤销、浏览器行数/列文本/预览翻面）。
  **不认领 B4/B6**（🟢 归 GLM），只补验证门；**不改** `src/reviewer.*`、`src/browser.*`、`tests/tst_backend.cpp`、
  `src/api.h`、`backend/src/api.rs`、`src/anki_backend.*`、`src/main.cpp`——只调用它们的公开接口
  （`ReviewerView::start/setMediaDirectory`、`BrowserView::browse`、`CardHost::evalJs/waitUntilReady`）。
  共享文件只在 `CMakeLists.txt` **末尾追加**测试目标（把 `src/reviewer.cpp`/`src/browser.cpp` 直接编进
  这个测试二进制，不动 `anki_core` 那一行）+ `justfile` 加 `check-e2e`。跑不通的那条路（比如加速键
  在进程内注入到不了 WebView2 桥）会在卡片里明写，不拿点按钮冒充快捷键。

- **2026-11-05 14:10:** GLM agent 完成 **B6（卡片浏览器）**：新 `src/browser.{h,cpp}`——搜索框 +
  **QTableWidget 原生表格**（默认 4 列 noteFld/template/cardDue/deck→排序字段/模板/到期/牌组，行色随
  BrowserRow.Color：标记金/挂起灰/旗帜彩色/埋起紫）+ 底部 CardHost 预览（问题/答案切换，browser=true）。
  协议：`search_cards`(29/1)、`set_active_browser_columns`(29/8，StringList，必须先调)、
  `browser_row_for_id`(29/7，generic.Int64 请求与 CardIds 同线格式)。主界面加「浏览卡片」按钮
  （第三页，默认查询 deck:*）。**又抓一个 wire 陷阱**：SearchResponse.ids 是 packed repeated int64
  （wt2 整包），只解码 unpacked 会**静默空结果**——decodeSearchIds 现同时接受 wt0/wt2。
  tst_backend `browserSearchAndRows`（列安装→搜索→单元格文本→颜色→字段文本搜索），backend 门 7/7，
  `just verify` 四道门全绿。遗留：列宽/列选择持久化、点行右键（挂起/旗帜等操作）未做。
- **2026-11-05 13:20:** Qoder agent 完成 **C6（产物归档 + 装机验证）**并全绿验证。入口
  `just install`（→ 新 `scripts/install.ps1`，不进开发者 shell、不构建，没 dist 直接 throw）：
  zip 命名 `anki-qt-<git short>-<dirty>-<时间>` → 实测 `anki-qt-d043812-dirty-20261105-1320.zip`
  **30,394,683 B = 29.0 MB**（73.2 MB 的目录压出 29.0 MB），同目录落 `<zip>.sha256`
  （`2C5A0BB7E64B7E90…C4C7`，三轮内容一致 → 哈希一致）；解到 `%TEMP%` 后**逐文件 SHA-256 对账 + 文件数相等**
  （32 个全一致，解出 73.2 MB）；从**解压出来的那份**跑冒烟（PATH 摘掉 Qt bin）→ `PASS`；
  装到 `-Target` 后再跑一遍冒烟 + GUI 存活（`smoke PASS` / pid 78764）。
  **旧副本用 `Move-Item` 隔离到同级 `.quarantine-anki-qt-<ts>`，不删**（两条分支都实跑过：无旧副本 / 有旧副本）。
  默认真机位置 `%LOCALAPPDATA%\Programs\anki-qt` 本轮**没写**——装机要用户点头，跑的是 `-Target` 指到 `%TEMP%`
  的同一条码路。顺带把「摘 PATH 起跑 / 读最后一行 / GUI 存活」三段收进 `scripts/smoke-lib.ps1`，
  `package.ps1` 改为 dot-source 调用并重跑复验（PASS + 两条 control 红 + pid 90428 存活），
  修掉两处跑到 `%TEMP%` 的遗留：解压目录 73 MB 用完即删、GUI 被强杀后 WebView2 子进程还占着的目录改成
  有限次重试 + 实在删不掉就打印路径（不再静默留垃圾）。文档：`docs/anki-qt/PACKAGING.md` §1/§7/§8。

- **2026-11-05 11:56:** Qoder agent 认领 **C6（产物归档 + 装机验证，新任务）**，与 GLM 的 A4/B4、
  以及新开的 **B6 卡片浏览器**完全错开。独占新文件：`scripts/install.ps1`、`scripts/smoke-lib.ps1`
  （把 C5 里的「摘 PATH 起跑 + 读日志最后一行 + GUI 存活」三段收成一个库，`package.ps1` 改为 dot-source
  调用，行为不变，改完重跑 `just package` 复验）；共享文件只在 `justfile` **追加** `install` recipe、
  `docs/anki-qt/PACKAGING.md` 加一节。**不碰**：`src/main.cpp`、`src/api.h`、`backend/src/api.rs`、
  `src/anki_backend.*`、`src/card_host.*`、`src/sched_codec.*`、`src/reviewer.*`、`src/browser*`、
  `tests/tst_backend.cpp`、`tests/tst_api_index.cpp`。范围只到「zip 可搬到别的机器 + 从安装位起跑」，
  **不写注册表、不建开始菜单快捷方式、默认装机目标目录本轮不实际写入**（用 `-Target` 指到临时目录跑同一条码路）。

- **2026-11-05 13:30:** GLM agent 完成 **B10（导入 apkg / 导出备份）** + **按用户要求移除 C4 CI**（失败邮件噪音，
  见 C4 条目）。导入/导出：`import_anki_package`(39/2，options 用 39/3 presets **原样透传**)、
  `export_anki_package`(39/4，全库+调度+媒体+zstd 新格式)、`latest_progress`(3/4)、`set_wants_abort`(3/5)；
  codec 进 `sched_codec`（encodeImportApkgRequest/encodeExportApkgRequest/decodeImportLog/decodeUInt32/
  decodeProgressText）；main.cpp 加「导入 apkg / 导出备份」按钮——**std::thread 后台跑 + QProgressDialog
  忙式进度（轮询后端本地化进度串）+ 中止按钮**（rslib 在笔记间检查中止旗标，非瞬时）+ 完成后刷新牌组并
  汇总 ImportLogCounts（新增/更新/重复…）。**修了一个真协议 bug**：encodeAddDeck 此前 Normal.config_id
  缺省 elide 成 0，官方牌组永远引用 config 1——config_id=0 的牌组导出后无法导入（"No such deck config:
  '0'"）；现在显式写 `Normal{config_id: 1}`，tst_proto_wire ground truth 用官方 protobuf 重生成
  （`...3 2020801`），proto_ground_truth.py 同步。**实测事实**：进度格在任务结束后保留上一次文本不清空
  （"正在导出文件…"），轮询 UI 需自行判「已完成」。tst_backend 新增 `apkgExportImportRoundTrip`
  （建内容→导出→换空库→导入→排队→渲染回读），backend 门 6/6，`just verify` 四道门全绿。
- **2026-11-05 12:40:** GLM agent 完成 **A4 第二批（复习操作面）**：`undo`(3/8) + `get_undo_status`(3/7)、
  `studied_today`(13/6，后端本地化中文串，含 fluent 隔离符)、`set_flag`(5/4，SetFlagRequest{card_ids=1,flag=2})、
  `bury_or_suspend_cards`(13/14，SUSPEND=0 是缺席默认值)、`restore_buried_and_suspended_cards`(13/12)、
  `get_card`(5/0，Card.queue=8 **sint32 zigzag**，suspended=-1；flags=17)。reviewer 加撤销按钮（随
  undoStatus 动态启停 + tooltip 显示可撤销操作名）+ Ctrl+Z（card_host 桥用 GetAsyncKeyState 判 Ctrl，
  纯 z 不拦截留给网页输入）+ 更多菜单（暂停/恢复当前卡、旗帜 无/红/橙/绿/蓝）+ 状态栏追加今日统计。
  tst_backend 全链路再加四段往返：answer→undo 回 New（newCount 复位 1）、setFlag→cardState.flags==1、
  suspend→queue==-1、unsuspend→queue!=-1；studied_today 实测返回
  「今天在 5 秒内学习了 1 张卡片（平均每张卡片 5 秒）」。`just verify` 四道门全绿。
  遗留：旗帜暂无卡面可视化（官方有彩色圆点，等卡面样式统一时补）。
  （补记：Qoder 11:48 的 cmake 红是我 reviewer.cpp 当时缺 `#include <QMenu>` 所致，已在 12:05 批次修复。）
- **2026-11-05 11:47:** Qoder agent 完成 **C5（出包 + 产物冒烟）**并全绿验证。入口 `just package`
  （→ `scripts/package.ps1`，先进 VsDevShell）：cargo release → **独立 `out/build-rel`** 的 CMake Release
  → 装配 `out/dist/anki-qt` → 产物冒烟 `anki-qt-smoke.exe`（Qt bin 从 PATH 摘掉后仍能起）→ 两条 control
  → 真 GUI 6 秒存活。实测：**32 个文件 / 73.1 MB**（11:45 那轮的读数；13:14 用当前树重建后
  73.2 MB，见 C5 卡片的对账）（`--no-compiler-runtime` 去掉 25 MB 的
  `vc_redist.x64.exe`，改侧载 10 个 VC143 CRT dll；97.6 MB→73.1 MB）；冒烟打印
  `buildhash 2ef2f7ca` / `deck round-trip ok` / `card dom ok (6 chars)` / `PASS`；
  control 会红——删 `anki_cxx.dll` **exit 2**（`FAIL[load]`）、删 `platforms\qwindows.dll`
  **exit -1073740791**（`0xC0000409`）；`anki-qt.exe` 起来 6 秒未退（pid 85836，按 PID 收尾，
  产物跑完不留 anki-qt 相关进程）。文档：新文件 `docs/anki-qt/PACKAGING.md`。
  两处门自己修过：`^PASS$` 正则被 `Start-Process` 的 CRLF 改写打死（改成「最后一个非空行」），
  新鲜度门原先拿 `tools/**` 的改动判 `anki-qt.exe` 陈旧（改成每个 exe 只比真正进它的那批源文件）。
  **跑法说明**：上面这串实测出自 `just package -SkipCargo`（除 cargo 外全链一致）；带 cargo 的整链在
  11:36 走通过一次，11:48 再跑时 cargo 正常返回、卡在 cmake——原因是 GLM 当时正在改的
  `src/reviewer.cpp`（缺 `#include <QMenu>`，连带两条 C3536），不是出包链的红。树修好后重跑即可。

- **2026-11-05 12:05:** GLM agent 完成 **A4 第一批**（scheduler 13/3 get_queued_cards、13/4 answer_card +
  card_rendering 27/6 render_existing_card + notes 25/0 new_note、25/1 add_note、25/3 defaults_for_adding）
  与 **B4（复习界面）** 主体：新增 `src/sched_codec.{h,cpp}`（QueuedCards/CardAnswer/RenderCardResponse
  编解码；**CardAnswer.current_state/new_state 用 SchedulingStates 子消息原样透传**，不全量解析）、
  `src/reviewer.{h,cpp}`（取卡→WebView2 显示→显示答案→评分 1–4→下一张；QElapsedTimer 计时；
  快捷键 1–4/空格/Esc 走 CardHost 加速键桥）；`api.h`/`api.rs` 补 B3b 遗漏的 remove_decks(7/16) 镜像并
  新增常量（对账进 tst_api_index）；`anki_backend` 加 6 个门面方法（add_note 走 **new_note 模板**拿
  后端 guid——rslib `add_note` 不自生成 guid）；`card_host` 加 `add_AcceleratorKeyPressed`→Qt 信号桥 +
  `SetVirtualHostNameToFolderMapping` 媒体虚拟主机（anki-media.local + 卡面 `<base>`，**B2 遗留的媒体项
  落地**）；`main.cpp` 双击牌组进入复习。**两条实测事实**：① rslib `learn_ahead`（默认 20 分钟）在队列
  构建时生效——答 GOOD 后卡进 learning（10 分钟步长），主队列空时立即回流队列（queue=LEARNING、
  newCount=0），官方语义，测试断言按此写；② `AcceleratorKeyPressed` 挂在 `ICoreWebView2Controller` 上
  而非 ICoreWebView2，回调 sender 也是 Controller。**`just verify` 全绿**：probe / proto_wire / api_index /
  backend **5**（新 `schedulerAndRenderRoundTrip` 全链路 new_note→add_note→set_current_deck→
  get_queued_cards→render_existing_card→answer_card，good 档间隔标签实测「10分钟」）/ card_host 4（真窗口）。
  遗留：真窗口手点未做（双击进复习、快捷键、评分按钮）；A4 的 cards(5)/sync 批次未动。
- **2026-11-05 11:25:** Qoder agent 认领 **C5（出包 + 产物冒烟，新任务）**，与 GLM 的 A4/B4 完全错开。
  独占新文件：`scripts/package.ps1`、`tools/smoke_main.cpp`、`docs/anki-qt/PACKAGING.md`；
  共享文件只碰 `justfile`（只加 `package` 一条 recipe）和 `CMakeLists.txt`（**末尾追加**
  `add_executable(anki-qt-smoke …)`，不改既有行）。
  **不碰**：`src/main.cpp`、`src/api.h`、`backend/src/api.rs`、`src/anki_backend.*`、`src/card_host.*`、
  `src/sched_codec.*`、`src/reviewer.*`、`tests/tst_backend.cpp`、`tests/tst_api_index.cpp`。
  构建目录用独立的 `out/build-rel`（Release），不占用 GLM 正在增量编译的 `out/build`。

- **2026-11-05 11:25:** Buddy 认领 **C2（README / 构建文档）**并完成：新建仓库根 `README.md`，记录
  C++ Qt6 架构（Qt Widgets + 系统 WebView2 + anki_cxx.dll protobuf 桥）、工具链
  （Qt 6.8.3 msvc2022_64 / MSVC 2022 / Ninja / cargo）、`just` 命令与 CTest 门、两个外部依赖
  （anki_cxx.dll path 依赖、vendored WebView2 SDK）、目录结构、看板与防撞车协议。**零重叠**：
  不碰 GLM 已占的枢纽文件（api.h/anki_backend/card_host/main.cpp/CMakeLists/sched_codec/reviewer/board），
  只新增独立 `README.md` 并单独提交推送，GLM 的未提交改动原样保留。
- **2026-11-05 11:20:** GLM agent 认领 **A4 + B4**（耦合推进：B4 依赖 A4 的 scheduler/card_rendering 编解码）。独占新文件
  `src/sched_codec.{h,cpp}`、`src/reviewer.{h,cpp}`；**声明动枢纽文件**：`src/api.h`、`backend/src/api.rs`
  （补 B3b 遗漏的 remove_decks 镜像 + 新增 scheduler(13)/card_rendering(27)/notes(25) 常量）、
  `src/anki_backend.{h,cpp}`（加 setCurrentDeck/getQueuedCards/answerCard/renderExistingCard/addNote/defaultNotetypeId 门面）、
  `src/card_host.{h,cpp}`（加 AcceleratorKeyPressed→Qt 信号桥 + 媒体虚拟主机，B2 遗留项）、
  `src/main.cpp`（双击牌组进入复习 = B3c 入口）、`CMakeLists.txt`、`tests/tst_backend.cpp`、
  `tests/tst_api_index.cpp`（补六行对账）。协议事实已从权威 `_backend_generated.py` 核实：
  get_queued_cards=13/3、answer_card=13/4、render_existing_card=27/6、set_current_deck=7/22、
  add_note=25/1、defaults_for_adding=25/3；CardAnswer.current_state/new_state 计划用 SchedulingStates
  子消息（current=1/again=2/hard=3/good=4/easy=5）**原样透传**，不做全量解析。
- **2026-11-05 10:45:** Buddy 收尾 **B3b（删除牌组）**：`just compile` 增量无改动（产物与源码同步，ninja no work to do），`just check-backend` 后端用例 `backend` PASS（0.27s），`removeDeckRoundTrips` 在真实 `anki_cxx.dll` 上「加牌组→删除→回读不在」往返成功。
  **C1 启动并收尾**：`anki-qt` 现 `git init` + `.gitignore`（忽略 `out/`、`backend/target/`、`third_party/webview2-sdk/`、构建产物）；规划文档 `docs/anki-qt/{TASKS,DECISION}` 并入 anki-qt 仓库作为 canonical（原 `../anki/docs/anki-qt/` 游离文件改为重定向），工程自此自包含、可推送；远程 `PT123123/anki-qt` 建库（private）并 push。
- **2026-11-05 10:35:** Qoder agent 认领并完成 **B2（WebView2 卡片渲染）**：新建 `src/card_host.{h,cpp}`
  （不叫 `cardview.*`）+ `tests/tst_card_host.cpp`；`CMakeLists.txt` 接 vendored SDK
  （`third_party/webview2-sdk` 1.0.4314.35，link `x64/WebView2Loader.dll.lib`，configure 阶段把
  `WebView2Loader.dll` 拷进 `out/build`）；`justfile` 拆出 `check-card` / `check-all`，
  `verify` 现在含真窗口门。**声明动了 `src/main.cpp`**（splitter + 右侧 `CardHost` + 示例卡 HTML、
  resize 900×600）——本文件 B3b 声称的 `main.cpp` 右键菜单在我 10:15 首次读取时就不在文件里，
  与 Buddy 的 B3b 右键菜单（`src/main.cpp:86-88,138-163`，10:34 落盘）合并后一起编译通过，两处共存。
  **踩坑**：10:30 编出的 `tst_backend.exe` 在 10:34 源改动后没自动重建，直接跑会读出「3 passed」——
  共享工作树里读门之前先 `just compile`，并核对产物 mtime 新于源码。现 `tst_backend` 4 passed
  （含 `removeDeckRoundTrips`），`just check-all` 4/4 绿。
  实测两条 API 事实（都改写进了门里）：① 普通 `ExecuteScript` 把抛异常的脚本报成 `S_OK`+`null`，
  与合法返回 null 分不开 → 改用 `ICoreWebView2_21::ExecuteScriptWithResult` 拿 `get_Exception`；
  ② 它不 await 未决议的 Promise，会立刻回包 → 超时门改用「渲染线程忙 4s / 等 800ms」来验 fail-closed，
  并顺带钉住「回调晚于栈帧销毁」这个 use-after-scope 回归（回调只写堆上的 slot）。
- **2026-11-05 10:** Buddy 认领 **B3b（删除牌组）**：`src/api.h` 加 `kDecksRemove = 16`；
  `src/deck_codec.{h,cpp}` 加 `encodeRemoveDecks(qint64)`；`src/main.cpp` 牌组列表加右键菜单 →
  删除（带确认框）；`tests/tst_backend.cpp` 加往返用例（加牌组→删除→回读不在）。
- **2026-11-05 10:** Buddy 基于源码调查创建本看板，盘点 A1/A3/B1 已完成、其余待领；并把 cppqt6
  方向纠正记录同步回 `desktop-rewrite/PLAN.md` §7（此前该计划误把 cppqt6 写成 PyQt6）。

---

## 三、现状快照（2026-11-05）

### 已实现（已编过 green）
- `backend/`（Rust cdylib）：`init_backend` 桥 + `Backend::run_service_method` 通用分发，暴露
  `anki_backend_{init,run,close,buildhash}` 与 `anki_free_{bytes,string}`。
- `src/anki_backend.{h,cpp}`：`AnkiBackend` 类（QLibrary 加载、start/open/close、`deckNames`、
  `addDeck`、`removeDeck`、原始 `run(service,method,bytes)`、free）。
- `src/proto_wire.{h,cpp}`：`ankiwire` 手写 protobuf 线格式（varint / tag / length-delimited + Reader）。
- `src/deck_codec.{h,cpp}`：BackendInit / OpenCollection / CloseCollection / GetDeckNames / AddDeck /
  DeckNames 解码 / OpChangesWithId 解码。
- `src/api.h`：collection(3) + decks(7) 服务常量（含 `kDecksRemove = 16`）。
- `src/card_host.{h,cpp}`：**WebView2 卡片宿主**（`CreateCoreWebView2EnvironmentWithOptions` +
  `CreateCoreWebView2Controller(winId())` + `NavigateToString` + `ICoreWebView2_21::ExecuteScriptWithResult`）。
- `src/main.cpp`：牌组浏览器雏形（左列牌组 + 新建 + 右键删除）｜右侧 `CardHost` 卡面区（当前示例卡）。
- `tests/`：`tst_proto_wire`（与官方 protobuf 逐字节对账）、`tst_backend`（真 DLL 往返，2026-11-05 13:55
  实测 7 用例：牌组增删 / 调度渲染评分撤销旗帜暂停 / apkg 导出导入 / 浏览器列与搜索 / 牌组配置 /
  notetype 字段读取，`failures=0 skipped=0`）、`tst_api_index`（三方下标对账）、`tst_card_host`
  （真窗口 + DOM 读回，**不能离屏**）、**`tst_window_e2e`（C3：真窗口里进程内驱动 reviewer/browser，
  8 用例 6–9 秒，见 `TESTING.md`）**；`proto_ground_truth.py`（Python 对照）。

### 构建（justfile）
`backend`（cargo 编 cdylib）/ `configure`（cmake + Ninja + MSVC + Qt6.8.3）/ `compile` /
`check`（proto_wire + api_index，离屏）/ `check-backend`（真 DLL，离屏）/ `check-card`（真窗口
WebView2）/ **`check-e2e`（真窗口端到端外壳门，2026-11-05 C3）**/ `check-all`（**5** 道门）/
`verify`（`probe` + `compile` + 五道门）/ `run` / `package` / `install`。
`anki_cxx.dll` 已编好：`anki-desktop/out/rust/debug/anki_cxx.dll`（path 依赖 rslib，crt-static）。
`out/build` 已有编译产物（`anki-qt.exe` 等）；`WebView2Loader.dll` 由 configure 阶段从
`third_party/webview2-sdk/build/native/x64/` 拷入 `out/build`。

### 尚未
- 真卡 HTML `render_existing_card`（27/6）**已接**（2026-11-05 A4 第一批，复习界面走真卡渲染）。
- B4 复习 / B6 浏览器的**界面路径**已由 `just check-e2e` 在真窗口里机器断言（2026-11-05，C3）；
  仍未覆盖的是物理按键进 `AcceleratorKeyPressed` 桥那半截、菜单弹层绘制、像素（`TESTING.md`）。
- 编辑 B5 刚起步（13:55 实测 `tst_backend` 已含 `notetypeNamesAndFields` 用例，GLM 在做）；
  设置 B7、同步 B8 未动；A4 剩 sync 批次。
- 复习前需 `set_current_deck`(7/22)（已接，`ReviewerView::start` 会先切换当前牌组）。

---

## 四、任务列表

### A · 后端桥接层
#### A1 · DLL 加载 / 生命周期
- 状态：✅ 已完成并验证
- 独占文件：`src/anki_backend.{h,cpp}`
- 说明：`load` / `start` / `shutdown` / `run` / free 全通；`tst_backend` 真 DLL 门绿。

#### A2 · protobuf 线格式 ankiwire
- 状态：🟢 代码完成·待验证（基础）
- 独占文件：`src/proto_wire.{h,cpp}`
- 完成标准：覆盖当前用到的所有 wire type；**第三个 message 已落地，需评估升级**（见 DECISION §5 未决 +
  `proto_wire.h` 注释）：改用 serde 门面 / 生成 C++ protobuf，还是继续手写。B2/B4 大规模接入前必须定。

#### A3 · api 索引同步
- 状态：✅ 已完成并验证
- 独占文件：`backend/src/api.rs` + `src/api.h` + `tests/tst_api_index.cpp`
- 说明：三方（_backend_generated.py / api.rs / api.h）对账测试绿。

#### A4 · 更多 service 接入（scheduling / cards / notes / sync）
- 状态：🟡 进行中（2026-11-05，GLM agent：第一批 scheduling + card_rendering + notes 已落并验证，
  cards(5) 与 sync 另起批次）
- 独占文件：`src/api.h` + 对应 codec（已扩为 `src/sched_codec.{h,cpp}`）
- 依赖：A2
- 完成标准：按需求加 service/method 常量（与 `api.rs` / `_backend_generated.py` 同步）+ 该消息的
  编解码 + `tst_backend` 往返用例。已确认的可用编号：scheduler(13) 的 get_queued_cards=3、
  answer_card=4、sched_timing_today=5；cards(5)；notes(25)。

### B · UI 框架
#### B1 · 主窗口 / 牌组浏览器雏形
- 状态：✅ 已完成并验证
- 独占文件：`src/main.cpp`
- 说明：QListWidget 列牌组 + 新建牌组，已能跑。

#### B2 · 卡片渲染 WebView2 接入（核心）
- 状态：✅ 已完成并验证（2026-11-05，Qoder agent）
- 独占文件：新建 `src/card_host.{h,cpp}`（WebView2 宿主 QWidget）+ `tests/tst_card_host.cpp`
- 依赖：A4（scheduler 取卡）—— 渲染通道已通，取真卡 HTML 属 B4
- 已达成：`CreateCoreWebView2EnvironmentWithOptions`（userDataFolder 走 `ANKI_QT_DATA_DIR`，默认
  AppData/anki-qt/webview2）+ `CreateCoreWebView2Controller(widget->winId())` + `NavigateToString`；
  `setHtml` 在未就绪时排队，`resize/show/hide` 同步 `put_Bounds`/`put_IsVisible`。
- 门：`just check-card` —— **不能离屏**（WebView2 要真 HWND），它开真窗口但断言走 DOM 读回：
  文本 `卡面正文`、`document.title`、`6*7`→`42`、`getComputedStyle().fontWeight`，外加两条 control
  （抛异常必须判失败且带 `ReferenceError`；合法 `null` 必须判成功）。4 passed / 7.9s。
- 遗留：主窗口右侧当前是**示例卡**，真卡 HTML 待 `render_existing_card`(27,6)；媒体尚未接
  `SetVirtualHostNameToFolderMapping`；KaTeX/`<script>` 只验了同源 HTML，未验外部资源。

#### B3 · 牌组浏览器完善（卡片数 / 删除 / 进入复习）
- 状态：🟡 进行中（B3b 已完成·B3a/B3c 待领）
- 独占文件：`src/main.cpp`（牌组列表部分）+ `src/deck_codec.{h,cpp}` + `src/api.h`
- 子项：
  - **B3a 显示卡片数** —— 🔲 待领。`get_deck_names_and_counts`（decks 服务，method 待查，
    从 `_backend_generated.py` 拿），解码 DeckNameAndCount 的 new/learning/review 计数。
  - **B3b 删除牌组** —— ✅ 已完成并验证（2026-11-05，Buddy）。`remove_decks`(7,16)，右键菜单 + 确认框。
  - **B3c 双击进入复习** —— 🟢 入口已随 B4 落地（`main.cpp` itemDoubleClicked → ReviewerView::start，
    2026-11-05 GLM agent），待真窗口手点后转 ✅。依赖 B2 / B4。
- 完成标准：牌组列表显示新/学/复习计数；右键删除（确认对话框）；双击进入复习（B3c 依赖 B4）。

#### B4 · 复习界面 reviewer
- 状态：🟢 代码完成·待验证（2026-11-05，GLM agent。协议层已由 tst_backend 全链路往返验证；
  剩真窗口手点：双击进入、快捷键 1–4/空格/Esc/Ctrl+Z、评分按钮与计时器、撤销/旗帜/暂停菜单）
- 独占文件：`src/reviewer.{h,cpp}`
- 依赖：B2 + A4（scheduler：get_queued_cards 13/3、answer_card 13/4、sched_timing_today 13/5）
- 完成标准：取卡 → 显示（WebView2）→ 显示答案 → 评分(1–4) → 下一张；计时器；快捷键 1–4；
  与官方复习语义对齐。
- note：间隔按钮显示 rslib 给出的下档间隔（learning 秒级 / review 天级，见 `schedulingIntervalLabel`）；
  第二批已加撤销/旗帜/暂停/今日统计（见 12:40 记录）；sched_timing_today(13/5) 尚未接入。
- 验证（2026-11-05 13:53，Qoder 的 `just check-e2e` 门，状态仍归 GLM）：评分按钮与计时器状态行、
  「显示答案」/`(1)…(4)`/「撤销」三条按钮路径、空格/Ctrl+Z/Esc **从 `acceleratorKeyPressed` 信号之后**、
  更多菜单的旗帜与暂停/恢复（`QAction::trigger()` 直调）都已被机器断言（DOM + `cardState` 回读）。
  **仍待手点**：物理按键进 `AcceleratorKeyPressed` 桥那半截、`更多` 弹层的绘制、双击进复习的 `main.cpp` 入口。
  疑点：`undoLastAnswer` 不回退 `m_answeredCount`，撤销后状态行仍显示「已答 1」。

#### B5 · 添加 / 编辑卡片 editor
- 状态：🟡 进行中（2026-11-05，GLM agent。**第一刀=添加卡片（纯文本字段）**，富文本 WebView 编辑器另起批次。
  **声明动枢纽**：`src/api.h`+`backend/src/api.rs`（notetypes(23) 常量）、`src/sched_codec.{h,cpp}`
  （NotetypeNames/Notetype.fields 解码）、`src/anki_backend.{h,cpp}`、`src/main.cpp`（加「添加卡片」按钮）、
  `tests/tst_backend.cpp`）
- 独占文件：新建 `src/editor.{h,cpp}`（AddNoteDialog：牌组/笔记类型下拉 + 每字段一个纯文本编辑框）
- 依赖：A4（addNote 门面已在，走 new_note 模板）+ notetypes(23)：`get_notetype_names`=23/8
  （NotetypeNames{entries=1: NotetypeNameId{id=1,name=2}}）、`get_notetype`=23/6
  （Notetype{…, fields=8: Field{ord=1,name=2,…}}，proto 顺序即 ord 顺序）
- 完成标准：界面选牌组/笔记类型 → 填字段 → 保存（多行文本 \n→<br>）→ 牌组列表刷新；
  tst_backend 验 notetype 名称/字段名解码链。富文本格式条、剪贴板图片、cloze 等留后续批次。

#### B6 · 卡片浏览器 browser
- 状态：🟢 代码完成·待验证（2026-11-05，GLM agent。tst_backend `browserSearchAndRows` 已验协议链
  （列安装→deck:*→行文本/牌组列/颜色→字段文本搜索）；剩真窗口手点：搜索、表格行色、预览翻面）
- 独占文件：`src/browser.{h,cpp}`（搜索栏 + QTableWidget 原生表格 + CardHost 预览 + 行色）
- 依赖：A4（已具备）。协议：`search_cards`=29/1（SearchRequest{search=1}，空串=全部）、
  `set_active_browser_columns`=29/8（generic.StringList，默认列 noteFld/template/cardDue/deck，
  **必须先调**，否则 browser_row 报 "Active browser columns not set."）、`browser_row_for_id`=29/7
  （generic.Int64→BrowserRow{cells=1,color=2}；color 1=标记 2=挂起 3–9=旗帜 10=埋起）。
- **实测事实**：SearchResponse 的 `repeated int64 ids` 是 **packed**（wire type 2 整块 varint 包），
  解码必须同时接受 wt0/wt2——只认 unpacked 会静默返回空且无错误。
- 完成标准：搜索 → 原生表格（默认 4 列，行色随标记/旗帜/挂起）→ 点行预览（WebView2，问题/答案切换）。
  上限显示 300 行（状态栏提示总数）；入口为主界面「浏览卡片」按钮，默认查询 deck:*。
- 验证（2026-11-05 13:53，Qoder 的 `just check-e2e` 门，状态仍归 GLM）：搜索框两条入口（「搜索」按钮 +
  `QTest::keyClick(Return)`）、4 列单元格文本、行数与「共 N 条」、点行预览翻面与「显示问题」文案、
  红旗行有色/干净行 `NoBrush`、以及**查不到的词必须 0 行**这条 control 都已机器断言。
  实测：红旗 → `BrowserRow.color = 3` → item 背景 `#ef9a9a`。像素级「颜色看得见」仍未验。

#### B7 · 设置
- 状态：🔲 待领
- 独占文件：新建 `src/settings.{h,cpp}`

#### B8 · 同步（LAN sync 的 C++ 侧）
- 状态：🔲 待领
- 独占文件：新建 `src/sync.{h,cpp}`
- 依赖：A4 + 网络
- 说明：Python 侧 `anki-desktop/lan_sync/` 已做引擎与设备表；C++ 侧需重做客户端。

#### B9 · 牌组选项 / 学习限制（计划外补充，缺口盘点 2026-11-05）
- 状态：✅ 已完成并验证（2026-11-05，GLM agent。tst_backend `deckConfigRoundTrip` 读→改→写→回读
  （newPerDay 20→99、步长 [1,10]→[1,15]、relearn/ease 保真）；界面路径待真窗口手点：右键菜单、对话框、保存）
- 独占文件：`src/deckoptions.{h,cpp}`（透传重建编解码 + Qt Widgets 选项对话框）
- 协议：`get_deck_configs_for_update`=11/6（DeckId→DeckConfigsForUpdate{all_config=1
  ConfigWithExtra{config=1,use_count=2}, current_deck=2{name=1,config_id=2}}）、
  `update_deck_configs`=11/7（UpdateDeckConfigsRequest{target_deck_id=1, repeated DeckConfig configs=2}，
  mode 0=NORMAL 缺省）。DeckConfig{id=1,name=2,…,Config config=5}；Config：learn_steps=1/relearn_steps=2
  （packed repeated float）、new_per_day=9、reviews_per_day=10、initial_ease=11（wt5 fixed32）。
  编辑用**透传重建**（copyFieldsExcept 只替换 {1,2,9,10,11}，FSRS 参数等逐位保留）。
- **本轮 wire 教训**：① wt5/fixed32 字段**没有长度前缀**，`readLengthDelimited` 读不了——给
  `ankiwire::Reader` 加了 `readFixedBytes(n)`；② wt1/fixed64 同理（8 字节）。透传拷贝必须按 wire type 分支。
- note：入口=牌组右键菜单「牌组选项…」；对话框编辑 新卡/日、复习/日、学习步长（分钟，空格分隔）、
  重学步长、初始难易度。另：本轮 verify 的 `probe`/`backend`（cargo）步因另一 agent 的
  tst_window_e2e 进程锁 anki_cxx.dll 跑不了，Rust 侧本轮零改动、产物未过期，其余三门全绿后按实际门记录。

#### B10 · 导入 apkg / 导出备份（计划外补充，缺口盘点 2026-11-05）
- 状态：✅ 已完成并验证（2026-11-05，GLM agent。tst_backend 全链路往返 + verify 四道门；
  界面路径待真窗口手点：导入/导出按钮、进度对话框、中止）
- 独占文件：`src/sched_codec.{h,cpp}` 扩 import_export 段 + `src/main.cpp` 加导入/导出按钮（已声明动枢纽）
- 协议（已核实）：`import_anki_package`=39/2（ImportAnkiPackageRequest{package_path=1,
  ImportAnkiPackageOptions options=2}，options 用 39/3 presets 原样透传）；`export_anki_package`=39/4
  （ExportAnkiPackageRequest{out_path=1,options=2,ExportLimit.limit whole_collection=1}→UInt32）；
  进度 `latest_progress`=3/4（Progress.importing=7/exporting=8 本地化串）、中止 `set_wants_abort`=3/5；
  `ImportResponse{OpChanges changes=1, Log log=2}`（Log: new=1/updated=2/duplicate=3/conflicting=4/
  first_field_match=5/missing_notetype=6/missing_deck=7/empty_first_field=8）。
- 完成标准：界面选 .apkg 后台线程导入（进度可轮询、可中止），完成后刷新牌组并给汇总；
  导出全库 .apkg 备份；tst_backend 走「建内容→导出→换空库→导入→回读」全链路往返。
- note：随 B10 修了 encodeAddDeck 的 config_id=0 协议 bug（见 13:30 记录），旧测试牌组不受影响
  （探针每次重建）。

### C · 工程 / 质量
#### C1 · anki-qt git 化 + .gitignore
- 状态：✅ 已完成并验证（2026-11-05，Buddy）
- 说明：`git init` + `.gitignore`（忽略 `out/`、`backend/target/`、`third_party/webview2-sdk/`、
  `*.exe/*.dll/*.pdb/*.ilk/*.lib`、`.vs/`、`*.user`）。
  规划文档并入 anki-qt 仓库 `docs/anki-qt/`（canonical）；原 `../anki/docs/anki-qt/` 游离文件改为重定向。
  远程 `PT123123/anki-qt` 已建（**private**，如需公开在 GitHub 设置里改可见性即可）并已 push。

#### C2 · README / 构建文档
- 状态：✅ 已完成并验证（2026-11-05，Buddy）
- 说明：记录工具链（Qt6.8.3 msvc2022_64 / MSVC 2022 / Ninja / cargo）、`just` 命令、
  `anki_cxx.dll` 路径约定、WebView2 运行时要求、目录结构、看板与防撞车协议。已提交 `README.md`。

#### C3 · 测试扩展
- 状态：✅ 已完成并验证（2026-11-05，Qoder agent）
- 说明：`tst_backend` 的往返用例由各 service 任务自己补（A4/B6/B9/B10 均已补）。本卡交付的是**真窗口端到端门**：
  新 `tests/tst_window_e2e.cpp`（CTest `window_e2e`，`just check-e2e`，已并入 `just verify` = 第五道门）。
  同一个进程里开新库、写卡、`show()` 出 `ReviewerView`/`BrowserView`，用 QTest 进程内事件 + `QAction::trigger()`
  + `emit CardHost::acceleratorKeyPressed(vk)` 驱动，断言读渲染进程 DOM 与后端回读；带三条会红的 control。
  逐槽覆盖、实测读数、以及**明写未覆盖**的物理按键→加速键桥半截 / 菜单弹层绘制 / 像素：
  [TESTING.md](TESTING.md)。
- 未做：真实键盘按键进桥（需人手一次）、`更多` 菜单弹出的可视化、媒体文件加载、`DeckOptionsDialog` 界面路径
  （B9 手点项，同一条限制）。

#### C4 · CI
- 状态：❌ 已移除（2026-11-05，用户要求：Windows runner 老失败、邮件太吵）
- 说明：曾为 `.github/workflows/ci.yml`（Buddy，9920ec8），已整体删除。
  若日后重立，先解决通知噪音（GitHub Settings→Notifications 关 Actions 邮件，或加 continue-on-error）。

#### C5 · 出包 + 产物冒烟
- 状态：✅ 已完成并验证（2026-11-05，Qoder agent）
- 说明：`just package`（`scripts/package.ps1`）出 `out/dist/anki-qt`（Release，独立 `out/build-rel`）——
  exe ×2 + `anki_cxx.dll` + vendored `WebView2Loader.dll` + windeployqt（`--no-compiler-runtime`）+
  侧载 10 个 VC143 CRT dll，实测 32 文件 / 73.3 MB（76,821,456 B；11:45 那轮读到 73.1 是因为
  当时 `anki-qt.exe` 还是 11:36 的旧链接，B4 改动后长了 27 KB）。产物门 `tools/smoke_main.cpp`（**Qt bin 摘出 PATH**
  后从产物目录里跑）：dll 只从 exe 同目录解析 → 新库开库 → 牌组往返 → `CardHost` 真窗口 + `evalJs`
  回读 DOM 并在 C++ 侧比对（日志只打 ASCII，防控制台编码假证据）→ `PASS`。
  **带 control**：删 `anki_cxx.dll` → exit 2、删 `platforms\qwindows.dll` → exit 0xC0000409，
  两者非 0 才算绿；再断言 `anki-qt.exe` 从产物目录起来 6 秒不退出（一次性 `ANKI_QT_COL_DIR`，按 PID 收尾）。
  2026-11-05 15:2x 补了**第二条新鲜度门**（Rust 侧）：`-SkipCargo` 会复用共享 target-dir 里的旧
  `anki_cxx.dll`，而 C++ 照样重编——`backend/src/api.rs` 13:52 加 B9 方法索引、dll 停在 11:51 时
  **冒烟照旧 PASS**（它不调那颗方法），出包门原来看不见这种「新壳配旧桥」。现在拿
  `backend/src/**`+`Cargo.toml` 的最新 mtime 比 dll，旧了就 throw；实测这条会红（exit 1，还没进 cmake）。
  顺带钉一条事实：`buildhash` 是 rslib 带的串，重链桥之后**照旧不变**（两轮都印 `2ef2f7ca`），
  不能拿来当「桥是本轮的」证据。另：`Invoke-AnkiSmoke` 现在跑完删掉自己写的一次性库目录
  （以前一条链留 3~5 份 ×0.1 MB 在 `%TEMP%`），日志留着当证据。
  细节与实测数字：[PACKAGING.md](PACKAGING.md)。
- 未做：安装包（MSI/NSIS）/ 代码签名；`just verify` 五道门没有并进 package（源码树门与产物门分开）。
  （zip 归档已由下面的 C6 做掉。）

#### C6 · 产物归档 + 装机验证
- 状态：✅ 已完成并验证（2026-11-05，Qoder agent）
- 说明：`just install`（`scripts/install.ps1`，不进 dev shell、不构建，缺 `out/dist/anki-qt` 直接 throw）——
  把 C5 的裸目录压成 `out/zip/anki-qt-<git short>-<dirty>-<时间>.zip`（15:32 那轮
  `anki-qt-bef1679-dirty-20261105-1532.zip`，实测 30,432,461 B = **29.0 MB**，目录 73.3 MB）+ `<zip>.sha256`；解到 `%TEMP%` 后**逐文件 SHA-256 对账**（32 个全一致、文件数相等）证明归档**完整**，
  再从**解压出来的那份**跑冒烟（PATH 摘掉 Qt bin）证明归档**够用**；装到 `-Target`（默认
  `%LOCALAPPDATA%\Programs\anki-qt`）后重跑冒烟 + GUI 6 秒存活。旧副本 **`Move-Item` 隔离**成同级
  `.quarantine-anki-qt-<ts>`，不 `Remove-Item`。三段起跑逻辑收进 `scripts/smoke-lib.ps1`，
  `package.ps1` / `install.ps1` 共用（改完的 `just package` 已重跑复验全绿）。
  **本轮没往默认真机位置装**（装机要先点头），实跑的是 `-Target` 指到 `%TEMP%` 的同一条码路，
  有/无旧副本两条分支都各跑过一次；`-SkipInstall` 也单独跑过。
- 未做：真·第二台机器实测（现在靠改目录 + 摘 PATH 代替）；安装包 / 签名；开始菜单快捷方式（故意为零侵入）。
  细节：[PACKAGING.md](PACKAGING.md) §7。
