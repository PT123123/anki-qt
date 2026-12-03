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

- **2026-12-03:** 图像遮挡支持对齐与成组/拆组（B67）。多选时对齐到选区包围盒，单选时对齐到
  画布：左/水平居中/右/顶/垂直居中/底（Shift+L/H/R/T/V/B，工具栏「对齐」菜单同效）。
  「成组」把所选遮挡统一成最小 `cN`（同一张卡显示多个遮挡），「拆组」让共用序号的第二个及
  之后形状各拿新序号；两者都进撤销栈。顺带修正撤销/重做会清空选区的问题：现在保留仍然存在
  的索引。门：`imageocclusion` 扩到 15 条（四向对齐、撤销/重做、成组/拆组与回滚）。

- **2026-12-03:** 图像遮挡画布支持缩放与平移（B66）。视图为「适配 + 缩放 + 平移」三层变换，
  形状几何仍存图片像素，所以保存/撤销/命中都不受视图影响。Ctrl+滚轮以指针为锚点缩放
  （50%–500%，步进 1.1），普通滚轮纵向平移，中键或空格+左键拖动平移，工具栏「复位视图」
  回 100%。门：`imageocclusion` 扩到 14 条（Ctrl+滚轮进/出、普通滚轮只平移、复位、
  中键拖动位移、围绕中心缩放不改变 pan）。

- **2026-12-03:** 增强图像遮挡画布的编辑能力（B65）。选择工具从单选升级为多选：单击选中、
  Shift/Ctrl 加选、空白处拖框圈选、整体拖动；选区显示八向缩放手柄，单选直接改该形状，
  多选按组包围盒等比缩放（最小 4px）；所有结构修改（新建、删除、拖动、缩放、复制、方向键微调）
  进入快照式撤销栈，Ctrl+Z 撤销 / Ctrl+Y 或 Ctrl+Shift+Z 重做（上限 100 步）。
  Ctrl+A 全选、Ctrl+D 复制（同一 `cN` 的形状一起复制并分配新序号，偏移 10px）、Delete 删除、
  方向键微调（Shift 为 10px）。工具栏补「全选」「复制」按钮。门：`imageocclusion` 扩到 13 条
  （多选、Shift 加选、复制新序号、撤销/重做、全选删除、手柄缩放与撤销、框选）。

- **2026-12-03:** 迁移 gpui 的图像遮挡编辑（B64）。`image_occlusion` 37/1
  `get_image_occlusion_note` 读回已有笔记：图片字节、`header`/`back_extra`/`tags`、
  `image_file_name`、`occlude_inactive`，以及 `occlusions` 的重复组（`shapes` + `ordinal`）；
  `properties` 的 `left/top/width/height` 与椭圆的中心点/rx/ry 还原成画布用的
  `ImageOcclusionShape`，并按 `ordinal` 稳定排序（后端用哈希表，回包顺序不稳定）。对话框新增
  编辑模式：载入图片与形状、锁定换图（37/5 不带 image 字段），保存走 37/5
  `update_image_occlusion_note`。入口在浏览器「批量操作 → 编辑图像遮挡…」，只接受单条选中；
  非图像遮挡笔记显示后端返回的错误。门：`imageocclusion` 扩到 12 条（更新请求字段、回包解码、
  协议错误 oneof、真 dll 建-读-改-回读、非 IO 笔记报错、对话框载入后改标题再保存回读）。

- **2026-12-03:** 迁移 gpui 的图像遮挡基础创建（B63）。新增 `src/imageocclusion.{h,cpp}`：
  选图/拖入图片后在高亮画布上拖出矩形或椭圆遮挡，可切换选择工具移动、Delete 删除；
  遮挡按 `{{cN::image-occlusion:<shape>:left=…:top=…}}<br>` 编码，经
  `image_occlusion` 37/4 `add_image_occlusion_note` 交给 Anki 原生服务导入媒体并创建/复用
  Image Occlusion 笔记类型；标题、答案补充与标签一并写入。入口在牌组详情「图像遮挡」按钮，
  保存前切换到当前牌组。门：新 CTest `imageocclusion` 4 条（矩形/椭圆线格式、请求字段与
  notetype_id 省略、真 dll 建笔记后按标签搜回、离屏对话框在选图与绘制前保持禁用保存）。

- **2026-12-03:** 迁移牌组选项的单牌组上限覆盖（B62）。`deck_config` 的
  `DeckConfigsForUpdate.CurrentDeck.Limits` 之前只原样回写，现在解析 review(1)、new(2)、
  desired_retention(7) 三个 optional 字段并显示在「当前牌组覆盖」三行输入里，留空即继承预设；
  保存时用 `encodeConfigLimits` 重写这三项，`review_today`/`new_today` 及其 active 标志
  （3–6）逐字节保留。键入校验：上限 0–100000，保留率 0.70–0.97；显式 0 与缺失不同
  （proto3 optional），不会被当成「继承」。门：`fsrssim` 扩到 15 条（Limits 编解码、
  对话框保存回读）。

- **2026-12-03:** 迁移牌组选项的预设管理并修正更新请求字段号（B61）。「复制预设 / 重命名 /
  删除预设」走 `decks` 19/20 同族的 `deck_config` 更新请求：复制会新建预设并应用到当前牌组，
  重命名保留 id，删除后引用它的牌组恢复默认预设（默认预设不可删）。同时修正
  `card_state_customizer` 应为字段 5（此前误写 6，会把字符串塞进 `limits`），并把
  `DeckConfigsForUpdate.CurrentDeck.Limits` 原样回写到请求字段 6，避免保存时清掉单牌组上限；
  请求还会回写 `fsrs_health_check`(11)。门：`fsrssim` 扩到 13 条（更新请求字段、预设身份重写、
  真 dll 复制/重命名/删除回读）。
- **2026-12-03:** 补全牌组选项的 FSRS 区块（B60）。启用 FSRS、目标保留率 0.70–0.97、最大间隔、
  七天简单日负荷、新卡不受复习上限限制都可编辑并写回；`updateDeckConfigs` 新增带显式集合开关的
  重载，选项保存发送用户选择，其余调用方继续沿用自动保留。门：`fsrssim` 扩到 11 条（新增 FSRS
  字段重写与对话框保存回读），并输出 `out/snap/deckoptions-fsrs.png` 供人工核对。
- **2026-12-03:** 迁移 gpui 的「新建筛选牌组」表单（B59）。名称、一到两条搜索条件（各自上限与
  11 种排序）、重排调度勾选；`decks` 19 取回未保存模板，20 创建，模板里的预览延迟等字段原样
  保留，只替换 `reschedule` 与 `search_terms`。入口在牌组面板「新建筛选牌组…」按钮与右键菜单；
  创建后自动选中新牌组。门：新 CTest `filtereddeck` 4 条（模板保留、模板解码、真 dll 创建/重建、
  离屏渲染截图）。
- **2026-12-03:** 迁移 gpui 的 FSRS 参数优化器，并修复牌组选项保存会清空集合级开关的问题（B58）。
  ① `scheduler` 13/30 `compute_fsrs_params`：请求（搜索、当前参数、忽略日期、重学步数、健康检查）
  与响应（新参数、复习条数、optional 健康检查结果）编解码；`DeckOptionsDialog` 增加
  「优化 FSRS 参数」按钮，成功后只改写 Config 字段 6 并写回当前预设。
  ② `UpdateDeckConfigsRequest` 之前只带 `target_deck_id` 与 `configs`，proto3 会把缺省字段写成
  false —— 普通保存牌组选项会关闭 FSRS 并清空自定义脚本。现在 `updateDeckConfigs` 先读取当前
  集合开关（customizer / fsrs / new_cards_ignore / apply_all_parent_limits）再原样回写。
  ③ `DeckConfigsForUpdate` 增加解析字段 6/9/11 与 Config 45/46（参数搜索、忽略日期）。
  门：`fsrssim` 扩到 9 条（新增优化器请求/响应、参数重写保留其它字段、更新请求开关）。
- **2026-12-03:** 迁移 gpui 的「FSRS 学习量模拟器」并补默认参数回退（B57）。
  ① `src/fsrssim.{h,cpp}`：两页对话框（每日复习模拟 / 目标保留率工作量），模式分段控件、
  七天简单日芯片（100% / 50% / 0% 循环）、天数与额外新卡输入、汇总卡片与 12 段聚合柱状图；
  工作量页可在记忆量 / 每日用时 / 每日复习数 / 每小时新增记忆四种指标间切换。
  ② 协议：`scheduler` 13/33 `simulate_fsrs_review`、13/34 `simulate_fsrs_workload`；请求 15 个
  字段（packed 重复浮点、optional 封禁阈值），两个响应（逐日数组 / 保留率 map）解码。
  ③ `DeckConfigsForUpdate` 增加解析 `defaults`（字段 3）：预设尚未保存 FSRS 参数时回退到
  Anki 的 FSRS-6 默认权重，并在对话框状态行说明。
  ④ 入口：牌组右键「FSRS 学习量模拟器…」与「牌组选项」对话框按钮。
  门：新 CTest `fsrssim` 7 条（请求编码、两个响应解码、真 dll 两种模拟、两页离屏渲染截图）。
- **2026-12-03:** 迁移 gpui 的「自定义学习」并加强为六种模式（B56）。
  ① `src/customstudy.{h,cpp}`：左侧模式导航 + 右侧自适应面板（深/浅色同源 QSS，圆角卡片、
  主按钮强调色），额度页显示「今日还可增加 X 张 / 已额外增加 Y 张」。
  ② 协议：`scheduler` 13/27 `custom_study`、13/28 `custom_study_defaults`；请求 oneof
  （新卡/复习额度、遗忘天数、提前天数、预览天数），以及 7 号 cram 子消息（kind / card_limit /
  include / exclude）。cram 是本移植相对 gpui 的增量。
  ③ 额度模式只延长当前牌组今日上限；其余模式创建/复用「自定义学习进程」筛选牌组，
  对话框记住新筛选牌组 id，主窗口刷新后直接进入学习。
  ④ 入口：牌组详情「自定义学习…」按钮 + 牌组右键菜单；筛选牌组上禁用并提示。
  门：新 CTest `customstudy` 4 条（六种请求编码、defaults 解码、真 dll 延长额度并建筛选牌组、
  对话框六页离屏渲染 + 额度提交）；深色截图人工核对布局。
- **2026-12-03:** 继续对齐 gpui 的复习输入交互，补 B55「输入答案 / 挖空点按揭示 /
  Ctrl+0–7 旗帜」。
  ① `typeanswer`（新模块）：解析 rslib 留下的 `[[type:…]]`（普通 / `cloze:` / `nc:`），
  问题面换成 `<input id=typeans>`，答案面用 `compare_answer`（27/15）的 diff 替换，
  挖空答案经 `extract_cloze_for_typing`（27/16）按当前 ord 收窄；空字段按 aqt 规则移除占位。
  ② 页面脚本：输入框 focus/blur 让宿主关掉加速键桥（否则数字/空格/r 被壳层吞掉），
  Enter 在页内提交；`.cloze[data-cloze]` 点按揭示。
  ③ 修复页面→宿主消息的真实缺陷：`JSON.stringify` 后 `postMessage` 会被 WebView2 再包一层
  字符串，宿主的对象解码器全部拒收（B33 符号键实际也受影响）；改为直接 post 对象。
  ④ Ctrl+0–7 由 `CardHost` 的 AcceleratorKeyPressed 桥认领（0 清除），与 gpui 一致。
  ⑤ 加固：Enter 在输入法组词（`isComposing` / keyCode 229）时不提交；Escape 让输入框失焦，
  把快捷键交回壳层；输入框聚焦期间暂停自动前进，失焦再恢复；小键盘 Ctrl+0–7 与主键盘等价
  （抽成 `flagShortcutForKey` 纯函数便于测试）；新增填空输入答案端到端槽（只含 c2 的笔记，
  验证按 `ord+1` 取期望值）。
  门：新 CTest `typeanswer` 7 条用例；`window_e2e` 增 3 槽（输入答案+旗帜、挖空点按、
  填空输入答案）；`reviewshortcut` 增脚本回归；`api_index` 通过。

- **2026-12-01:** 继续对齐 gpui 的笔记类型管理，补 B54「模板与笔记类型管理」。
  ① `notetypes`（服务 23）编码器/解码器：完整 `Notetype`（字段/模板/配置/未知 `other`
  字节原样保留）、`NotetypeUseCounts`、`NotetypeId`、`StockNotetype`、`generic.Json`；
  ② 壳层新增「笔记类型…」对话框：列出全部类型与笔记数，改名、增删改字段与排序字段、
  增删模板并编辑正/背模板与 CSS、新建基础/填空类型、删除（带使用数确认）、恢复标准模板；
  ③ 后端 `addStockNotetype` 走 `get_stock_notetype_legacy` → JSON 原样 → `add_notetype_legacy`。
  门：新 CTest `notetype`（线格式往返含 `other`、空 id 省略；真 dll 改名+改字段写回读回、
  新建并删除 stock 类型）；全量 CTest **34/34** 全绿。

- **2026-11-30:** 继续移植 anki-gpui 复习入口，补 B43「V / Shift+V 录音回放」。
  ① 新增 `VoiceRecorder`：`QAudioSource` 采 44.1kHz 单声道 16 位 PCM，自写 44 字节
  WAV 头并在停止时回填长度；无麦克风/格式不支持时返回可读错误。
  ② `AudioPlayer::playFile` 支持绝对路径回放；`Shift+V` 开始/停止录音并在停止后立即回放，
  `V` 重播最近录音，没有录音时提示「还没有录音」。
  ③ 门：`audio` 增 2 槽（绝对路径回放+缺失文件、WAV 头布局）、`reviewshortcut` 增
  `record-voice`/`replay-voice`、`window_e2e` 增 1 槽（无录音时 V 的提示）；全量 CTest 24/24 全绿。

- **2026-11-30:** 继续移植 anki-gpui 复习入口，补 B42「Shift+A 自动前进」。
  ① `deck_config` 增加解码 seconds_to_show_question(41)/seconds_to_show_answer(42)/
  question_action(36)/answer_action(43)；`Shift+A`（页面映射 `'A'`）切换本轮自动前进。
  ② 开启后按预设延迟自动翻面；答案面按预设动作（埋卡/Again/Good/Hard/提醒），
  提醒动作保留当前卡并在提示栏说明；关闭或答题/跳过时定时器立即停。
  ③ 门：`reviewshortcut` 增 `toggle-auto-advance`；`window_e2e` 增 1 槽
  （写入 1s/1s/Good 预设 → 未按 Shift+A 不前进 → 按后自动翻面并评分完成），
  全量 CTest 24/24 全绿。

- **2026-11-30:** 继续移植 anki-gpui 复习入口，补 B41「E 编辑当前笔记」。
  ① 新增 `EditNoteDialog`：按笔记类型显示字段名，把字段 HTML 转成纯文本编辑，
  保存走 `notes.update_notes`（沿用加载到的 mtime/tags），保留撤销记录。
  ② 复习器 `E`/`e` 与「更多 › 编辑笔记…」发 `editNoteRequested(noteId)`，主窗口打开对话框；
  type-answer 输入时按键仍留给网页。
  ③ 门：`reviewshortcut` 增 `edit-note`；`window_e2e` 增 1 槽（改字段→保存→后端读回并留撤销），
  并在复制测试里加断言：菜单「编辑笔记…」确实带着当前笔记 id 发信号。

- **2026-11-30:** 继续移植 anki-gpui 复习入口，补 B40「Ctrl+Alt+I 上一张卡信息」。
  ① 评分成功时记住本轮最后一张已答卡，`Ctrl+Alt+I` 与「更多 › 上一张卡信息…」用同一
  `CardInfoDialog` 打开它；本轮还没答过则提示后返回。
  ② 页面脚本的 Ctrl+Alt 小表补 I 键，仍只在非输入控件拦截。
  ③ 门：`reviewshortcut` 增 `previous-card-info` 解码与脚本断言。

- **2026-11-30:** 继续移植 anki-gpui 复习入口，补 B39「Ctrl+Delete 删除当前笔记」。
  ① `Ctrl+Delete` 与「更多 › 删除笔记…」走 `notes.remove_notes`（25/7），连带删卡、保留撤销记录；
  删除后刷新撤销按钮与队列（清空内存队列，必要时进完成页）。
  ② 编码器新增 `RemoveNotesRequest`；页面脚本在 Ctrl（无 Alt/Shift）下识别 Delete。
  ③ 门：`reviewshortcut` 增 `delete-note`；`reviewactions` 增真 dll 槽——删笔记后按 nid 搜不到卡、
  撤销记录非空、撤销后卡片回来。

- **2026-11-30:** 继续移植 anki-gpui 复习入口，补 B38「Ctrl+Alt+E 复制到新笔记」。
  ① 复习器「更多 › 复制到新笔记…」与 `Ctrl+Alt+E` 读取当前笔记，发 `copyNoteRequested(类型, 字段)`；
  壳层打开 `AddNoteDialog` 并新增 `prefill()`：选好笔记类型，把字段 HTML 经 `QTextDocument`
  转成可编辑纯文本填入，保存仍走原有 `addNote`。
  ② 页面脚本把 Ctrl+Alt 组合统一成一张小表（N=忘记卡、E=复制笔记），仍只在非输入控件拦截。
  ③ 门：`reviewshortcut` 增 `copy-note`；`window_e2e` 增 2 槽——菜单信号携带真实类型/字段，
  以及预填后点「保存」确实建出可搜到的新笔记。

- **2026-11-30:** 继续移植 anki-gpui 复习调度入口，补 B37「忘记当前卡（重置为新卡）」。
  ① `Ctrl+Alt+N` 与「更多 › 忘记这张卡（重置为新卡）」都调用 `scheduleCardsAsNew`：
  先取 `ScheduleCardsAsNewDefaults`（context BROWSER=0），再把 `restore_position`/`reset_counts`
  带回 `ScheduleCardsAsNewRequest`（log=true），与官方客户端一致、保留撤销记录。
  ② 页面脚本在 Ctrl+Alt 组合下单独识别 N，仍只在非输入控件拦截，其余组合照旧放行。
  ③ 门：`reviewshortcut` 增 `forget-card` 解码/脚本槽；`reviewactions` 增 1 槽——真 dll 里
  先评分离开新卡队列，再重置 → queue 回 0、撤销记录非空、撤销后恢复非新状态。

- **2026-11-30:** 继续移植 anki-gpui 复习入口，补 B36「O 打开牌组选项」。
  ① 复习器「更多」菜单新增「牌组选项…」，页面快捷键层新增 `O`/`o` → `deck-options`
  （仍走非输入控件才拦截的通道，type-answer 不受影响）。
  ② 复习器只发 `deckOptionsRequested(deckId)` 信号，由主窗口打开既有 `DeckOptionsDialog`，
  与牌组页同一入口、同一份保存逻辑。
  ③ 门：`reviewshortcut` 增 `deck-options` 解码/脚本槽；`window_e2e` 增 1 槽，触发菜单项并断言
  信号携带当前牌组 id、无错误弹窗。

- **2026-11-30:** 继续移植 anki-gpui 复习快捷键，补 B35「音频传输 + 卡片信息」。
  ① `5` 暂停/继续当前音轨、`6`/`7` 后退/前进 5 秒、`I` 打开卡片信息面板；
  都走 B33 建立的页面捕获通道（非输入控件才拦截），type-answer 打字不受影响。
  ② `AudioPlayer` 新增 `togglePause` / `seekRelative` / `isPaused`，`seekRelative` 把
  位置夹到 `0..duration-1`；`reviewshortcut` 脚本与新 action 白名单同步扩展。
  ③ 门：`reviewshortcut` 增 1 槽（新键位映射与解码）、`audio` 增 1 槽（30s WAV 真实播放中
  暂停→继续→seek 不打断）；全量 CTest **24/24** 全绿（含 window_e2e）。

- **2026-11-30:** 继续移植 anki-gpui 旗帜名称自定义，补 B34「旗帜名称」。
  ① 读：`flagLabels` 存在集合配置里（{"1":…,"7":…} 对象），缺失/空白回退默认 `红旗…紫旗`；
  写入用 `set_config_json{key:"flagLabels", undoable:false}`。复习器「更多」菜单的 7 个旗帜项
  改为按配置显示名称，并加「重命名旗帜…」对话框，保存后即时刷新菜单。
  ② 读配置用 `get_all_config`（9/4）而非 `get_config_json`（9/0）：**新建集合里该键不存在**，
  `get_config_json` 会报 `No such value: 'flagLabels'`，但「还没改过」是正常态，不该当读取失败；
  `get_all_config` 缺键不报错，缺项回退默认。
  ③ 门：新 CTest `flaglabels`（5 槽：默认名 7 项、新集合读默认、自定义往返、空白回退、拒绝非 7 项）；
  `just check-flaglabels`；`window_e2e` 的旗帜项断言从「红」改为「红旗」。
  全量 CTest **24/24** 全绿（含 window_e2e）。

- **2026-11-30:** 继续移植 anki-gpui 复习快捷键，补 B33「符号快捷键」。
  ① `-` 埋卡、`=` 埋笔记、`!` 挂笔记、`@` 挂卡、`*` 标记笔记、`M` 打开「更多」菜单，对齐 gpui。
  卡片在 WebView2 里，桥只转发 1–4/空格/R 等安全键，所以符号键走页面：注入捕获阶段 keydown，
  忽略 INPUT/TEXTAREA/contentEditable（type-answer 仍可打字），命中就 `preventDefault` +
  `postMessage({type:'anki-review-shortcut',action})`；宿主按白名单分发到既有动作。
  ② 桥的 1–4 评分改为「Shift 未按下」才消费：Shift+1/2/8（`!` `@` `*`）留给页面，不再误判为评分。
  ③ 门：新 CTest `reviewshortcut`（7 槽：六种 action 解码、拒绝音频/链接/未知/坏 JSON、脚本形状）；
  全量 CTest **23/23** 全绿（含 `window_e2e`）。

- **2026-11-30:** 接管并补完 anki-gpui 回迁的「搜索构造器」（B31）与「复习器笔记级动作」（B32）；
  B31 同时修好原 WIP 留下的编译错误与一个真 bug。
  ① **B31 搜索构造器**：条件列表 → JSON 搜索树（`searchTreeFromConditions`）→ Rust 侧 `search_dsl`
  转成官方 `SearchNode` → rslib `build_search_string` → 搜索串；浏览器「搜索构造器」按钮开对话框、
  实时预览。**真 bug**：`buildSearchString()` 原先把整段回复当 UTF-8，实际是 `generic.String`
  protobuf（带 `0x0A`/长度前缀，预览显示 `\n\u0006is:due`）；改读 field 1 后正常。另修
  `QJsonArray::fromList`（Qt6 无此 API）导致 `searchbuilder.cpp` 编不过。
  ② **B32 笔记级动作**：复习器「更多」菜单加「标记笔记 / 埋藏笔记 / 暂停笔记（可恢复）/ 设置到期日」，
  对齐 gpui 的 `*` / `=` / `!` / Ctrl+Shift+D；标记走集合 `marked` 标签，埋藏/暂停走
  `bury_or_suspend_cards` 的 `note_ids` 臂（整条笔记的所有卡），恢复走 13/12，到期日走 45/7。
  ③ **门**：新 CTest `searchbuilder`（13 槽，纯 JSON 形状 + 真 dll 渲染）与 `reviewactions`
  （8 槽，真 dll 建一次性集合、读回队列状态）；`just check-searchbuilder` / `check-reviewactions`。
  实测两门全绿（13/13、8/8），全量 CTest **22/22** 全绿（含 window_e2e / card_host /
  cardlink / notelink / audio / lansync_*），`anki-qt.exe` 全量重链通过。
  ④ **踩坑**：本机交付 shell 的 `$env:ProgramFiles` 为空，`just` 的 DevShell 起不来；
  `cmd /c vcvars64.bat && cmake --build` 直连即可。

- **2026-11-30:** WorkBuddy agent 把 anki-gpui 的「保存搜索 + 搜索历史」搬进 anki-qt（B30），
  补上浏览器的两个下拉；gpui 的「搜索构造器」留到下一批（要改 Rust 后端的 C ABI）。
  ① **保存搜索**：存集合的 config 表，键名用官方的 `savedFilters`，所以桌面客户端 / 安卓版 /
  anki-qt 看到的是同一批，同步时也一起走。读走 `get_all_config`（9/4）而不是
  `get_config_json`（9/0）——后者在键不存在时报错，「还没保存过」是正常状态不该算失败；
  写走 `set_config_json`（9/1），`undoable=false`。覆盖同名要先问一句。
  ② **搜索历史**：只存本机偏好，不进集合、不参与同步；最近使用优先、最多 30 条、
  重复的移到最前、去重忽略大小写。浏览器顶栏加「已保存搜索」（每条一个子菜单：应用/删除
  +「保存当前搜索…」）与「最近搜索」（+「清空搜索历史」）。
  ③ **门**：新 CTest `savedsearch`（`tests/tst_savedsearch.cpp`，7 槽，真 dll 往集合 config
  写进去再读回来）+ `window_e2e` 新槽（真实窗口里搜索进历史、走真实模态对话框保存、
  从菜单应用、从菜单删除）。协议常量按规则 8 三处同步（api.rs / api.h / tst_api_index.cpp）。
  ④ **踩坑**：`unique_ptr<QSettings>` + 只前向声明 → MSVC C2338；
  `QSettings` 不可拷贝，构造时直接 `make_unique`。
  ⑤ **注意**：搜索历史写的是用户偏好目录，所以门里必须把存储换成临时 ini
  （`BrowserView::setSearchHistoryFile`），否则测试会往用户真实偏好里塞历史。

- **2026-11-30:** WorkBuddy agent 把 anki-gpui 的「双链」搬进 anki-qt（B16 的姊妹功能 B16b），
  同批还回迁了 gpui 的「跳过本轮」「LAN 免配对直连」「UDP 端口回退」「单实例互斥」「exe 内嵌图标」。
  ① **双链（[[笔记名]]）**：字段里写 `[[笔记首字段]]` 或 `[[笔记首字段|显示文字]]` 就是一条笔记级
  wikilink；`src/notelink.{h,cpp}` 解析目标（按大小写不敏感去重、**纯数字目标排除**——那是 B16 的
  卡片 ID 链接，两套语义不抢），再用 Anki 原生搜索解析标题得到**出链**（当前 → 目标，首字段必须
  精确匹配）与**回链**（目标 → 当前，字段里必须真的是双链而不是碰巧提到标题）。
  复习器「更多」菜单加「双链关系…」：面板列出 `当前笔记 → 目标` / `目标 → 当前笔记` / 互链，
  点一条就跳到那条笔记的链路（可「返回上一层」）。卡面脚本把标题双链换成 `<a class="qt-notelink">`，
  点击 postMessage `{type:'anki-notelink',title}` → 宿主按标题找笔记并打开面板（复习器与浏览器都注入）。
  AddNoteDialog 加「插入笔记双链…」，按标题搜一条笔记插 `[[标题]]`。字段原文一律不改。
  ② **门**：新 CTest `notelink`（`tests/tst_notelink.cpp`，真 dll + 真 WebView2，7 槽）——解析与
  去重、数字目标不归本功能、消息解码只认自家消息、真后端上「甲 ← 乙 ← 丙」三条笔记的出链/回链
  方向、按标题反查（含大小写不敏感）、无链接笔记图谱为空、真 WebView2 里标题链接变可点锚点且
  点击把标题原样送回宿主。`window_e2e` 加一槽：卡面上 `.qt-notelink` 锚点存在、「更多 → 双链关系…」
  打开的面板列出目标笔记、点卡面双链能弹出目标面板。
  ③ **踩坑（自己的错，已修）**：新门里抄 collectionDir() 时把 `QDir(dir).removeRecursively()`
  写成了 `parent.removeRecursively()`——删的是**父目录**，也就是整个 `out/build`；表现是编译报
  "not a CMake build directory"，而后续 CTest 全变成 "Not Run"。第一版 `[[甲]] [[甲]] [[a]]`
  的期望值也写错了（甲与 a 是两个不同目标）。两条都是门自己抓出来的。

- **2026-11-08:** Qoder agent 把**卡面发音**从「页面自己 `audio.play()`」改成**宿主原生播放**，
  补了新门 `audio`，并在真库副本上量到了真实出声。
  ① **病因（实测，不是猜）**：WebView2/Chromium 的自动播放策略下，未激活文档里
  `audio.play()` 会抛 `NotAllowedError: play() failed because the user didn't interact with the
  document first`，旧脚本用 `.catch(function () {})` 一口吞掉——卡面文字正常、永远没声。
  旧实现还有第二个坑：`<audio src>` 用 `encodeURIComponent` 拼文件名（真库 31,893 个媒体里
  **13,860 个**带 unicode/空格，如 `pronunciation_ja_ない.mp3`）。
  ② **方案**：后端 27/3 `extract_av_tags` 把渲染后的卡面拆成「文本 + 有序 AVTag」——文本里的
  `[anki:play:{q|a}:N]` 标记由页面换成 ▶ 按钮，按钮只 `postMessage({type:'anki-audio',side,index})`；
  播放交给宿主的 `AudioPlayer`（QMediaPlayer + QAudioOutput），文件名走 `QUrl::fromLocalFile`。
  TTS 走 27/1 `all_tts_voices` + 27/2 `write_tts_stream`：后端在 GUI 线程外合成（`QtConcurrent` +
  `QFutureWatcher`），WAV 按 sha1 缓存在 `QStandardPaths::TempLocation/anki-qt-tts/`，速度夹在
  [0.5, 6.0]；语音匹配按 aqt 的规矩（名字/语言把空格与 `-` 换成 `_`，先同名同语种，再同语种第一个，
  `available=false` 视为不可用）。重播键 **R / F5**；自动播放与「答后重播是否带问题面」读牌组配置
  `disable_autoplay`(23) / `skip_question_when_replaying_answer`(26)（两者在 proto 里是**取反**存储）。
  缺文件、缺语音都在底栏写人话（「音频文件缺失：xxx」「没有说法语的语音」类），不再静默。
  ③ **真库实测**（集合副本 `out/audio-probe/col2`，deck 1793887430884，不碰真收集目录）：
  首张卡 `1466015465177` = `pronunciation_ja_ない.mp3`（Forvo，0.70s / 64kbps / 44.1kHz 单声道）。
  启动后**自动播放**：默认渲染设备峰值 **0.4125**（756 次采样里 42 次过阈值），anki-qt 自己的
  音频会话（会话 PID = 应用 PID）峰值 **0.2718**；stderr 里 FFmpeg 原样打出
  `Input #0, mp3, from '.../col2/media/pronunciation_ja_ない.mp3'`。在卡面里点 ▶（CDP 触发
  `postMessage` 那条真路径）：设备峰值 **0.6138**。端点 `muted=False volume=0.17`。
  取证工具与产物都在 `out/audio-probe/`（`meter.ps1` 走 WASAPI 会话峰值表，`run.err.txt`、
  `autoplay-meter.txt`、`replay-meter.txt`）。**没动真库**；CDP 注入的按键不会进
  `AcceleratorKeyPressed`（那是真实键盘专用通道），所以答案面靠下面的 `window_e2e` 覆盖。
  ④ **门**：新 CTest `audio`（`tests/tst_audio.cpp`，离屏，10 槽）——extract 解码（未知字段 skip
  作 control）、截断必须报错、`available` 缺省为真、speed 走 fixed32、标记脚本（断言脚本里
  **没有** `createElement('audio')` / `.play()`）、消息契约的 5 条拒绝 control、按序播两个生成的
  WAV（FFmpeg 真 demux）、缺文件仍走完队列。`tst_backend` 加 `ttsSynthesizesWavThroughTheRealBackend`
  （真 dll：本机列到 3 个 zh-CN 语音 `Microsoft Huihui/Yaoyao/Kangkang`，全部 `available=true`；
  合成「发音测试」→ **58,126 B** 的 RIFF/WAVE，`tests=10 failures=0 skipped=0`）。
  `window_e2e` 的音频槽补断言底栏点名缺的文件。
  ⑤ **`just verify` 2026-11-08 实测 11/11 门 100% 通过**，两批：第一批 `Total = 67.01s`
  （`audio` 2.36s、`window_e2e` 33.12s）；补上 TTS 真合成槽后第二批 `Total = 87.55s`
  （`audio` 3.54s、`card_host` 19.13s、`window_e2e` 38.52s、`backend` 3.74s），布局门两批 10+3+1 绿。新门首跑即绿，按规矩补了**离树可红性**：
  源码副本先跑逐字节相同 control（10 槽 0 失败），再把 `decodeExtractAvTags` 的
  `entry.filename` 改成 `entry.text` → 10 槽 1 失败，红的正是 `extractAvTagsDecodesSoundAndTts`
  （`Actual "" / Expected "pronunciation_ja_それ.mp3"`），其余 9 槽保持绿；仓内源文件 SHA-256
  前后相等（`67aecfc0…71c4`），`out/build` 未动，副本树用完即删。

- **2026-11-05 23:1x:** Qoder agent 按用户「有没有设计意识」的反馈，把复习页从「上下两条通栏 + 四个角落
  各放一个控件」改成**居中阅读列 + 悬浮控制台**。
  ① **卡片垂直居中**：`setCardDocument` 在 `#qa` 外包一层 `#qt-stage`（flex column，
  `min-height: calc(100vh - 40px)`），`#qa` 用上下 `margin:auto` 居中；内容比视口高时 auto margin
  自动退化为 0，长卡仍从顶部开始滚动，不会裁掉开头。上一版卡片贴在顶部、下方一大片空。
  ② **控制台**：删掉通栏 `QFrame#reviewBar`，换成居中的 `QFrame#reviewDock`（最大 760px、圆角 14、
  surface 底 + 1px 描边 + 柔和阴影）。里面两行：meta 行（左计数，右时钟 + 耗时 + 撤销/更多两颗
  30px 圆图标按钮）和动作行（`显示答案` 320×46；答后换成四颗等宽 46px 评级纸片，平分面板宽度）。
  不再有点击目标孤零零落在 2545px 窗口的左右下角。
  ③ **顶栏**：只保留左上返回 + 居中牌组名；`resizeEvent` 里按 `dockWidth = clamp(width-32, 320, 760)`
  同时设置顶栏左右边距和 dock 宽度，使返回键与 dock 左边缘在同一条竖线上；右侧补 34px 平衡块，
  让标题相对列居中而不是被返回键推偏。计时从顶栏移进 dock。
  ④ **测试**：撤销/更多改成图标按钮后，`window_e2e` 改用 `objectName`（`reviewUndo` / `reviewMore`）
  查找，其余「显示答案」「(1)~(4)」「已答」断言不动。`just check-all` = **10/10 门 100% 通过，
  29.50 s**，`window_e2e` 9 个用例全 PASS。
  ⑤ **证据**：问答题面 `%TEMP%\anki-shot4.png`；答案面用一次性环境变量触发 `showAnswer()` 拍过
  （四颗等宽色块在 dock 内无裁切），拍完**已删除该开关并重编**。
  本轮**没有** commit / push / 装机。

- **2026-11-05 22:5x:** Qoder agent 按用户第二轮反馈再收一遍**复习页外壳**：返回键挪到左上角、
  底栏按钮严格居中、补矢量图标、窗口标题改 `anki-qt`。
  ① **顶栏**（新 `QFrame#reviewTop`）：左上角 34×34 圆形 `←` 返回键（tooltip / accessible name
  保留「返回」，不再占底栏），中间牌组名（`start()` 从 `deckNames()` 查，查不到回落「复习」），
  右侧时钟图标 + 耗时。卡片区因此比上一版少 40px 高，视觉上不再像「底栏挂着一排控件」。
  ② **底栏**改 1/0/1 三列 `QGridLayout`：左计数、中间「显示答案 / 四颗评级」、右撤销 + 更多。
  两侧 stretch 相等，所以中间那组是**几何居中**，不会因为左右宽度不同偏几像素；评级按钮改成
  带色底的纸片（红/橙/绿/蓝，深色下文字提亮），高度 40px。
  ③ **图标**：不再用 `QStyle` 自带位图，`glyphPixmap()` 用 QPainter 在 2× 画返回 / 撤销 / 更多 /
  时钟四种线稿，16–17px 下不发虚；`更多` 是 `setMenu()` 按钮，用
  `QPushButton#reviewSecondary::menu-indicator { image:none; width:0 }` 去掉 Qt 自带的第二个小三角。
  ④ **标题**：`MainWindow` 的 `setWindowTitle` 从「Anki Qt」改成「anki-qt」（`QSettings`
  的组织/应用名没动，避免丢配置）。
  ⑤ **实测**：`just check-all` = **10/10 门 100% 通过，22.19 s**；`window_e2e` 的 9 个用例全 PASS。
  问答题面截图 `%TEMP%\anki-shot4.png`（2545×1356）；答案面用一次性环境变量触发 `showAnswer()`
  拍过一张（四颗色块按钮居中，无裁切），拍完**已把该开关从源码删掉**再重编。
  本轮**没有** commit / push / 装机。

- **2026-11-05 22:35:** Qoder agent 按用户截图重做**复习页（B4）的视觉与交互**，并补第 8 个
  `window_e2e` 用例。用户原话：「比例、黑暗模式，还有按键啥的，你自己再改一下」——原图里牌面
  是白底 800px 纸片贴在浅色窗口正中、`[sound:xxx.mp3]` 原样当文字、底栏只有几颗小型灰按钮。
  ① **暗色**：`ReviewerView` 按 `QApplication::palette()` 的 Window 亮度判明暗（阈值 128），
  深色时给 `<html>` 加 `night-mode nightMode` + `data-bs-theme="dark"`、给 `<body>` 加
  `nightMode night_mode`（对齐 `aqt/webview.py`/`aqt/theme.py` 的约定）；外层 html/body 补
  palette 底色，800px 卡面居中成纸片而不是整窗白。**兜底**：模板没有 `night` 规则时（默认
  notetype 的 `styling.css` 就没有），在 body 顶部跑脚本扫 `document.styleSheets` 的
  `selectorText`，找不到就加 `qt-force-dark`，再由第二个脚本把亮背景（亮度 >170）和深文字
  （亮度 <80）逐个元素改写——上一轮残留的白色 `div.kanjipopup` 条带就是这一步修掉的。
  ② **音频**：`CardHost` 没有官方客户端那段 `[sound:]` 转换 JS，所以标签直接露出来。现在在
  `#qa` 之后跑 TreeWalker，把每个 `[sound:name]` 换成 `<audio preload=none>` + 30px 圆形按钮，
  点击播放/暂停，`ended` 复位；首个音频 `play().catch()` 不阻塞。
  ③ **底栏**：`← 返回 (Esc)` + 紧凑状态「新 · 学习中 · 待复习 · 已答」（今天的学习时长挪进
  tooltip）+ 居中的主按钮「显示答案 (空格)」（强调色、15px 粗体、11×38 padding）+ 答后换成
  四颗 38px 高评级按钮（红/橙/绿/蓝描边，`ease0..3`）+ 计时 + 撤销 / 更多（次要按钮），
  两端 stretch 让主按钮真正居中；整栏是 `QFrame#reviewBar` 的 surface 色 + 上边框。
  ④ **入口**：`main()` 新增 `--review <deckId>`，`MainWindow::startReview(deckId)` 直接落到
  复习页，取证不需要模拟点表。新增 `tst_window_e2e::reviewerRendersSoundTagsAndNightModeClasses`：
  同一张卡在浅色下断言 `false,false,1,false,false`（无 night 类、无 force-dark、1 颗音频按钮、
  DOM 里没有 `[sound:` 原文），切深色 palette + 点显示答案后断言 `true,true,1,false,true`；
  `PaletteGuard` 保证用例结束恢复全局调色板。
  ⑤ **实测**：`just check-all` = **10/10 门 100% 通过，33.24 s**；`just verify` 里
  `check-layout` 10 passed / 3 passed / 1 doc-test passed。`window_e2e` 的 8 个用例全 PASS
  （junit XML 读出，不走管道 stdout）。证据图 `%TEMP%\anki-shot4.png`（2545×1356，`PrintWindow`
  抓的深色复习页，含圆形播放键与居中主按钮）。答案侧四颗评级键由门验证，**没有**再拍像素图。
  本轮**没有** commit / push / 装机。

- **2026-11-05 22:3x:** Qoder agent 对导入结果做**只读回读**，补齐上一条的「还没看卡片」这一半。
  把运行中程序占用的 `collection.anki2` 复制成临时快照（`%TEMP%/anki-col-snap`）后用 Python 直读：
  ① `decks` 表 **51 行**，`cards` 合计 **29,639**（与导入前 `cards` 计数一致）；按牌组抽样：
   日语::Japanese V2K 3974、日语::标日初级(假名到中文)新背 2082、JLPT NEW-N1-核心 3662、
   日语::原子::Core2.3k v3 1972、正在::Kaishi 1.5k 1500 等；父牌组（如「日语」「NEW-JLPT」）本身
   计数为 0，卡片都挂在叶子牌组上，和 Anki 的存储模型一致。
  ② `notetypes` **27 种**（Basic / 问答题 / 填空题 / JLPT-NEW / Kaishi 1.5k / Japanese (Furigana1,
   Kanji2 V2K) 等），`fields` 表与之一一可解。
  ③ 抽样 note 内容正常：`私 | わたし | I (polite, general)`、`具 | ⓪①`、`する | する | to do`，
   字段分隔符/HTML 都没有被导入打乱。
  ④ 列表里 `日语::自制` 的双冒号做过像素级确认（15× 最近邻放大，CJK 字体下两个 `:` 的点对会并成
   两条横杠，不是单冒号）：后端 `get_all_deck_names` 已把 `\x1f` 换成 `::`，Qt 侧无需再改。
  本轮仍是只读；完成框留给用户自己关，未点任何 UI，**没有** commit。

- **2026-11-05 22:2x:** Qoder agent 给主窗口补**命令行导入**，并用真实牌组包做了一次端到端导入。
  `src/main.cpp` 把导入逻辑抽成 `MainWindow::importPackage(path)`（按钮与命令行共用同一条工作线程 +
  进度对话框路径）；`main()` 发现 `argv[1]` 是存在的文件就 `QTimer::singleShot(0, …)` 调它；
  `justfile` 的 `run` 改成 `run *args`，所以 `just run deck.apkg` 可用。
  ① **实测数据**：`work/import-src/collection-20261105.colpkg`（830 MB）→ 完成框回读
  **新增 25046 · 更新 0 · 重复 0 · 其他 0**；牌组页 **51 个牌组**（日语:自制、日语:语法、
  JLPT-NEW 等）；媒体目录 38,592 个文件 / 880 MB；`collection.anki2` 17 MB（WAL 同期 17 MB）。
  ② **通道**：导入在 UI 线程外跑，进度对话框全程可响应；完成后 `refresh()` 先刷新牌组再弹完成框。
  两张证据图由 `PrintWindow` 分别拍完成框与主窗口（导入期间未做任何点击自动化）。
  ③ **边界**：这次只证明了牌组与计数列表加载；导入后的牌组还没逐个点开看卡片（完成框是模态的，
  留在屏幕上给用户自己关）。复习页仍走 WebView2，理由见上一条。
  本轮**没有** commit，**没有**装机。

- **2026-11-05 22:0x:** Qoder agent 重做**主窗口（B1 牌组浏览器）**：删掉 WebView2 示例卡面，改成
  纯原生 Qt 界面；`src/main.cpp` 现在是「顶栏 + 牌组侧栏 + 牌组详情」三段式，页面根节点
  `#deckPage` **不再创建 `CardHost`**。左侧牌组列表保留双击进复习、右键菜单（开始复习 / 删除 / 牌组选项）；
  右侧详情显示牌组首字徽标、牌组名、四个统计块（牌组总数 / 新卡 / 学习中 / 待复习）、主次操作按钮
  （开始复习 / 添加卡片 / 浏览卡片 / 牌组选项 / 删除）。样式表按当前 palette 亮度生成明暗两套颜色，
  设置里改主题后关闭对话框会即时重刷。
  ① **计数语义**：选中牌组会调用 `setCurrentDeck` 再 `getQueuedCards(1,false)`，统计的是该牌组的
  到期队列；这与双击进复习时设置当前牌组一致。后端报错时统计块显示 `—`，不弹窗打断浏览。
  ② **证据**：`just compile` 后启动，`PrintWindow(hwnd, hdc, 2)` 实拍 916×639（深色，用户 `theme=dark`）；
  临时把主题切成 `light` 再拍一张确认浅色配色，随后把注册表值恢复为 `dark`。
  ③ **门禁**：`just verify` 全绿 **10/10 passed、`Total = 32.49 sec`**；`check-layout` 10+3+1 通过。
  ④ **还没换的 WebView 面**：`ReviewerView`（复习页）和 `BrowserView` 的预览条仍是 `CardHost`。
  原因是运行时没有 IR 产线（编译器是离线 headless Chromium，见 `docs/native-card-render/PLAN.md` §0），
  `CardIrStore` 的回落契约仍指向 WebView；等 IR 编译接线完成后再切。主窗口这一页现在已经完全没有 WebView。
  本轮**没有** commit，**没有**装机。

- **2026-11-05 21:1x:** Qoder agent 落 **B8 第四刀：配对会话编排（§4.1 双端，C++）+ 第 10 道 CTest 门**。
  新建 `src/lansync_pairing.{h,cpp}`（`PeerInfo` 编解码 + `PairingSession` 的 `begin` / `makeCommit` /
  `finishCommit` / `handleCommit`）、`tests/tst_lansync_pairing.cpp`（门名 `lansync_pairing`）；
  `CMakeLists.txt` 仍然追加式（只往 `anki_lansync` 源列表加一行、末尾加门）；`justfile` 加
  `check-lansync-pairing`。这一刀**不碰网络**：输入输出就是 §4.1 钉死的
  `{"pair_code","peer_info","envelope"}` / `{"peer_info","envelope"}`，§5 的 HTTP 与 429 限流另做。
  ① **读数**：`-o rep_pairing.xml,junitxml` 回读 `tests=11 failures=0 skipped=0`
  （11 槽 = init + cleanup + **9 条真用例**，名字带 `control` 的 1 条）；
  `just verify` 复跑 **10/10 passed、`Total = 22.15 sec`**（`lansync_pairing` 0.57s，`check-layout` 10+3+1）。
  ② **本刀的核心规矩**：`handleCommit` 里 `take()` 必须排在 `envelopeFromJson` / `openEnvelope` /
  `parsePeerInfo` 之前。畸形信封、解不开的密文、缺 `device_id` 的 `peer_info` 都会把码烧掉，同码再来
  正确报文只能得到 `pair_consumed`；错码则什么会话都不烧。反着写就是 §4.1 所说 20-bit 活码的**在线**穷举。
  ③ **与桌面对齐的三处**：`added_via` 展示端 `pair`、输入端 `manual`（`engine.py:339-353` 的
  `register_peer` + `_finish_pairing`，以及 sqlite `CASE WHEN added_via='manual'` 的粘住语义）；
  `endpoints` 留空（对端地址只能从 socket 拿，`engine.py:340` 注释）；响应里的 `security_code` / `peer_id`
  是桌面同样多给的本地字段，**输入端不采信**——SPEC 钉死的形状只有 `peer_info` + `envelope`。
  ④ **首跑即绿，所以红腿离树自证**：把 `lansync_pairing.cpp` 复制到
  `%TEMP%\lansync-pairing-red\`，用 ninja 原样参数重编，临时对象换进 `anki_lansync.lib` 后链接测试：
  control（逐字节相同，SHA-256 `a726c4f5…33b6` 与共享源文件相等）**11 槽 0 失败**；
  mutant（把 `take()` 挪到解包成功之后）**11 槽 3 失败**，红的正是
  `controlCommitBurnsTheCodeBeforeUnwrap` / `peerInfoWithoutDeviceIdBurnsTheCode` /
  `malformedEnvelopeIsBadEnvelopeAndBurnsTheCode`；另两条与顺序无关的用例保持绿（排除「整条通道坏了」）。
  事后回读共享源文件 SHA-256 仍为 `a726c4f5627ad8572eadce0470ddabef4af27fa5e66fe5c026c45595b69233b6`。
  ⑤ **仍未做**：§5 HTTP 路由与状态码映射、§3 mDNS、§6.1 apkg 数据面、§6.2 hub、配对界面
  （出码 / 扫码 / 安全码并排核对浮条）、§7 剩下的 `meta`/`sync_log`/`config`。
  本轮**没有** commit，**没有**装机。已同步 `docs/lan-sync/CHANGELOG.md` 与 `README.md`。

- **2026-11-05 21:2x:** Qoder agent 落 **B8 第三刀：配对码本（§4.1 服务端半边，C++）**。
  新建 `src/lansync_paircodes.{h,cpp}`（`PairCodeBook`，并进已有的 `anki_lansync` 静态库），
  覆盖 §4.1 的出码（6 位十进制 + 32B 贡献值）/ TTL 300s / 一次性消费 / 过期清扫；
  **不含** `/pair/begin` 的 127.0.0.1 限制（那是传输层规矩，本层没有 socket）、§5 传输、§6 数据面、界面。
  存储是独立 JSON 侧车 `pair_codes.json`，与 `trust.json` 分文件——配对成功那一瞬「消费码」和「写设备表」
  是两条写路径，共用文件必然出现后写覆盖先写。
  ① **读数**：`-o rep_store.xml,junitxml` 回读 `tests=34 failures=0 skipped=0`
  （34 槽 = init + cleanup + **32 条真用例**：19 条互信表 + 13 条码本）。
  `ctest --test-dir out/build` 复跑 **9/9 passed、Total = 20.23 sec**（`lansync_store` 1.50s，
  `check-layout` 10+3+1 绿）。
  ② **门的可红性（本轮新做的实测）**：这一刀第一次跑就全绿，没有现成红腿。于是照 ninja 原样的
  编译/链接命令，把 `lansync_paircodes.cpp` 复制到 `%TEMP%\lansync-pair-red\` 后改一处比较符
  （`take()` 的 `nowSecs > expiresAt` → `>=`），链临时 `tst_red.exe`，不碰 `out/build`：
  control（逐字节相同的副本）**34 槽 0 失败**；mutant **34 槽 2 失败**，红的正是
  `pairExpiryBoundaryIsStrictlyAfter` + `pairExpireKeepsCodeAtItsOwnExpiry`（两条「恰好落在
  `expires_at` 上」的边界用例），其余一条没动。事后源文件 SHA-256 =
  `0617d171a164b654c10bbe066d1fbbbf17b1851468042f2cc41411a077884d15`，与动手前相等。
  ③ **行为与桌面逐行对齐**（`anki-desktop/lan_sync/store.py:267-284`）：错码/码不存在同一个
  `pair_invalid`（不写盘、不泄露存在性）→ 已消费 `pair_consumed`（**先于**过期判断）→
  `now > expires_at` 才 `pair_expired` 并删行（`now == expires_at` 仍有效）→ 否则**先落盘**
  `consumed=true`，再交出贡献值。`take()` 只负责烧码；「先 take 再 unwrap」的调用顺序写在头注释里，
  因为反过来就是 §4.1 说的在线穷举。
  ④ **本端钉住的三处规格没写的地方**（照桌面行为，不新增规矩）：同码已有行时 `issue` 回
  `code_exists` 而不是覆盖（桌面是主键冲突）；过期未清扫的行照样占着码；`generateCode()` 用拒绝采样
  去掉 `2^32 % 10^6` 的取模偏置。已同步 `docs/lan-sync/CHANGELOG.md`。
  本轮**没有** commit，**没有**往 `%LOCALAPPDATA%\Programs\anki-qt` 装机。

- **2026-11-05 20:40:** Qoder agent 落 **B8 第二刀：互信表落盘（SPEC-v2 §4.5，C++）+ 第 9 道 CTest 门**。
  新建 `src/lansync_store.{h,cpp}`（并进已有的 `anki_lansync` 静态库）、`tests/tst_lansync_store.cpp`
  （门名 `lansync_store`）；`CMakeLists.txt` 仍然**只在末尾追加**；`justfile` 追加 `check-lansync-store`，
  并把 `check-lansync` 的选择器收紧成 `-R "^lansync$"`——`-R lansync` 会把 store 门一起捞进来，
  两道门的读数从此互相污染，看不出是谁红的。覆盖 §4.5 全部读写规矩（换 IP **不重置** `paired`/`first_seen`、
  `endpoints` 新地址在前且封顶 8、`manual` 来历粘住、重装只贴 `superseded_by` **不自动折叠**、
  损坏绝不报成空表）；**不含** §5 传输 / §6 apkg 数据面与 hub / §3 mDNS / 界面。
  ① **读数**：`-o rep.xml,junitxml` 回读 `tests=21 failures=0`（21 槽 = init + cleanup + 19 条真用例）；
  `just verify` 复跑 **9/9 passed、Total Test time (real) = 22.84 sec**（cargo dev 重链 37.00s，
  `check-layout` 10+3+1 绿，`anki-probe` PASS）；`ctest --test-dir out/build -N` 现列 9 道。
  ② **红腿是真红出来的**：第一次跑 19 槽**红 2 条**，回读规格后确认**两条都是我的期望写错、实现没错**——
  一条是我自己的封顶算术前后矛盾（11 个地址封顶 8，被挤掉的是最旧的 0/1/2 三个，我却断言 `10.0.0.2` 还在）；
  另一条是我把「重复报告同一个地址不许挪到队首」当成 §4.5 的要求，而 §4.5 那两行**只写了「新地址在前、最多
  留 8 个」**，重复怎么排规格没写。处理：改测试，并把重复地址排序**显式钉成本端选择（LRU）**，注释与
  `LAN-SYNC.md` 都写明「这不是规格原文」。这一步的判别只有一条依据——回读 SPEC，不是我的直觉。
  ③ **密钥的存放位置**：权威桌面 `anki-desktop/lan_sync/store.py:35` 把它单独放进 `device_secrets` 表，
  理由写在它的文件头里（`store.py:3`：任何 `/devices` 响应都不带密钥；删设备时 `store.py:191` 连密钥一起删）。
  本刀照抄这个意图：密钥**不进设备行**，
  改放顶层 `secrets` 段；门 `secretIsNotStoredInADeviceRow` 读的是**磁盘字节**，并带一条正腿
  （手工把 `secret_hex` 塞回设备行，检查器必须认出来——没这条，`!contains("secret")` 可能只是我筛错了字段名）；
  `removePeerTakesTheSecretWithIt` 钉「删设备连密钥一起删，别人的密钥不许连坐」，否则「取消配对」其实没取消。
  ④ **与 §7 的偏离已声明**：§7 给桌面写的是 `<profile>/lansync/sync.db`（SQLite）。这一版是 JSON 侧车。
  这张表**不参与跨端字节对账**（互操作由 `vectors.json` 管），所以换介质不影响协议；但代价写清楚：
  **cppqt6 读不了 PyQt6 那份 `sync.db`**，两边配对历史各存各的，而真要统一介质就得给 dist 多带
  `QtSql` + `plugins/sqldrivers/qsqlite.dll`。这是**口径问题**，没在竖切里自己换，已同步到
  `docs/lan-sync/CHANGELOG.md` 等另一端表态。
  本轮**没有** commit，**没有**往 `%LOCALAPPDATA%\Programs\anki-qt` 装机。

- **2026-11-05 20:1x:** Qoder agent 落 **B8 第一刀：LAN sync v2 协议核心的第三份实现（C++）+ 互操作向量门**。
  新建 `src/lansync.{h,cpp}`（`anki_lansync` 静态库）、`tests/tst_lansync.cpp`（门名 `lansync`，第 8 道 CTest 门）、
  `docs/anki-qt/LAN-SYNC.md`；`CMakeLists.txt` **只在末尾追加**（不碰 `anki_core` 与 Codex 在改的
  `add_executable(anki-qt …)`），`justfile` 追加 `check-lansync`。覆盖 SPEC-v2 §4.1 协商 / §4.2 信封 /
  §4.6 向量 / §4.7 配对二维码票据；**不含**传输（§5）、信任表（§4.5）、apkg 数据面（§6.1）、hub（§6.2）、
  mDNS（§3）、界面。AES-256-GCM 走 Windows CNG（`bcrypt.lib`），HKDF/HMAC/SHA-256 走 Qt，
  **没引 OpenSSL、出包链没有新 dll**。
  ① **读数**：`-o rep.xml,junitxml` 自己落文件 → `tests=21 failures=0`；`just verify` 复跑
  **8/8 passed**（`lansync` 0.20s，其余七道 0.12–11.01s），`check-layout` 10+3+1 绿，`anki-probe` PASS。
  ② **门的可红性实测**（不碰三方共享的权威文件，走重编）：ninja 原样吐出的编译/链接命令，只替换
  `-DANKI_QT_LANSYNC_VECTORS` 指向的 JSON，产物落 `%TEMP%\lansync-redctrl\`。逐字节相同的副本
  `21 passed, 0 failed`（先自证我的读写编码不撒谎），`kid` 末位改一个十六进制字符（3 处）→
  **`19 passed, 2 failed`**，红的正是 `kidAndSecurityCodeMatchVectors()` + `sealedEnvelopeMatchesVectors()`。
  两轮源码与命令完全一致，唯一变量是那份 JSON。回读 `docs/lan-sync/vectors.json` SHA-256
  = `29E60BE86D064C6BAF1E18BA0C1E0879A5D46192CFEA3F1C5B3A3AB15951D431`，与动手前相等 → 权威文件未被改。
  ③ **门内 7 条 `control*`**（每次绿都执行过）：AAD 分隔符参与认证（带一条正腿证明通道本来能解）、
  密文搬路由解不开、时间戳窗外 301s 红/窗内 299s 绿、重放（含换 kid / 换 nonce / 窗口过期三条边界）、
  kid 不匹配、定序不是装饰、密文翻 1 个 bit 检测。另有 `randomNonceIsActuallyRandom` 钉「nonce 留空真的随机」。
  ④ **本轮踩到的取证坑**（都写进 `LAN-SYNC.md`）：PowerShell 在 byte[] 上找模式的循环 2 分钟没跑完、
  烧 152s CPU，按 PID 杀掉（`vectors.json` 当时已复原，事后复核）；改文件用 `String.Replace` +
  `[IO.File]::WriteAllText`（UTF-8 无 BOM），**不要** `Get-Content`+`Set-Content`（会把里面中文写坏）；
  `-o rep.xml` 不带 `,junitxml` 时 QTest 落的是**文本**日志（扩展名骗人）；`BCRYPT_CHAINING_MODE` 是属性名、
  `BCRYPT_CHAIN_MODE_GCM` 是值，写成 `BCRYPT_CHAINING_MODE_GCM` 直接 C2065。
  本轮**没有** commit，**没有**往 `%LOCALAPPDATA%\Programs\anki-qt` 装机。

- **2026-11-05 19:50:** Qoder agent 修 **C5 出包门的 C++ 侧新鲜度断言**（它自己假红两次）+ **入口门别再手写清单**，整链复跑绿。
  ① **`just verify` 漏门**：`ir_card`/`card_ir_store` 落地后 verify 仍手写四道门的名单，**照印绿却跳过了两道**。
  改成 `verify = probe compile check-all check-layout`——`check-all` 走 ctest，`add_test()` 注册的**全部**跑，
  新门不可能再被入口漏掉。实测七道 CTest 门 19.04s、Rust `check-layout` 10+3+1 绿、整条 **1m10.665s**（冷 cargo +33s），
  `anki-probe` PASS。规则同步进根 `AGENTS.md`（明写「verify 不得枚举单道门」）+ TESTING.md 新章节。
  ② **旧 mtime 门把自己的正确构建判成失败**（19:30，`PACKAGE_EXIT=1`）：`src/main.cpp` 不是
  `anki-qt-smoke.exe` 的输入，B7 在 18:46 改 `main.cpp` 后 ninja 已正确重链，门却报「产物过期」。
  改成问构建系统本身：`ninja -C <build> -n anki-qt anki-qt-smoke` 必须回 `no work to do`（依赖图知道每颗 exe
  真正的输入，`tools/` 改动不会把 `anki-qt.exe` 判旧）。**control 实录**：`touch tools/smoke_main.cpp` 后
  smoke target 打 `[1/4] Automatic MOC … [4/4] Linking … anki-qt-smoke.exe`（throw），单独问 `anki-qt` 回
  `no work to do`（放行）。
  ③ **改完的新门自己又假红一次**（19:38，报错正文里明明白白带着 `ninja: no work to do`）：PS 里
  `-notmatch` 左边是数组时是**筛选器**不是布尔，那句恒存在的 `ninja: Entering directory` 让 `if` 恒真。
  先 `$lines -join "\`n"` 压成标量再匹配；两种输入都单独验过才敢接进链。
  ④ 全量复跑（带 cargo，release 58.17s）：dist 32 文件 / **76,836,304 B = 73.3 MB**（比 15:29 那轮多 14,848 B，
  全在 `anki-qt.exe`；`anki_cxx.dll` 仍是 31,951,872 B，**别拿 dist 总字节当 Rust 侧变没变的依据**）、
  冒烟 `PASS`（`deck round-trip ok id=1793879000117`）、control 删 dll exit 2 / 删 `qwindows.dll` exit
  `0xC0000409` 且最后一行为空（fastfail 前没机会写字节，这道门认退出码）、GUI `(pid 97924)`；
  `just install -Target %TEMP%\anki-qt-inst-1930` → `anki-qt-5f07756-dirty-20261105-1945.zip`
  **30,436,999 B = 29.0 MB**、sha256 `C34FDE9AB82EBB2C…EA70A`、解压件 32/32 逐文件一致、解压件冒烟 `PASS`、
  装机位 `smoke PASS` + GUI `(pid 99128)`。**`buildhash` 第三次照旧印 `2ef2f7ca`**（19:43:12 确实重链过）。
  ⑤ 清理门复验：这轮冒烟一共起 **5** 次，`%TEMP%` 里 `anki-qt-smoke-*` **目录数仍是 0**（只剩 5 对取证日志）；
  `anki-qt-control-*` 目录也没留。**数残留要数目录**——glob `anki-qt-smoke-*` 会把 `.log` 一起算进来（我先数出「10」就是这个）。
  ⑥ 机器上另有**不属于本轮**的 `anki-qt-smoke`（pid 82084，19:44:51，CPU 0s，映像路径已读不出）和 19:44:29 起的
  `cargo.exe`：并发写者在这棵树上跑（判据=我这轮 5 次起跑的日志 ts 里没有 19:44:51），**没按镜像名杀别人的进程**。
  文档同步：PACKAGING.md §2（两条新鲜度门 + 两次假红 + control 实录）/§3/§4/§5/§7/§8（「五道门」改七道）、
  TESTING.md 门表与「入口门别再手写清单」、README 门表、根 `AGENTS.md` 路障。
  **本轮没往 `%LOCALAPPDATA%\Programs\anki-qt` 装**（装机要点头），也没 commit。
  下一处真实空缺（已核对，未动他人文件）：Card IR 渲染器**还没接线**——`src/card_ir_store.*` 在 `src/**` 里
  **零调用者**，`add_executable(anki-qt WIN32 …)` 只链 `anki_core`（没链 `anki_ir`），IR 又由构建期 Node +
  headless Chromium 产出。这条缝横跨两块看板且要动 `src/reviewer.cpp`（GLM）与 `CMakeLists.txt`（Codex dirty），
  **先认领再动手**；真接了还要给 packaging 补 Qt6Svg + svg 插件的部署断言。


- **2026-11-05 18:46:** Codex 完成 B7 设置对话框与入口：系统/浅色/深色主题、删除牌组确认开关，QSettings 持久化。`just compile` 成功；未跑测试或手动 GUI 验证，留待验证。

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
- `src/audio_player.{h,cpp}`：**卡面发音的宿主播放器**——`extract_av_tags` 标记 → ▶ 按钮
  `postMessage` → QMediaPlayer 按序播放；TTS 走 `all_tts_voices` + `write_tts_stream`，
  GUI 线程外合成、按 sha1 缓存 WAV；缺文件/缺语音在底栏留人话（2026-11-08 B11）。
- `src/main.cpp`：牌组浏览器雏形（左列牌组 + 新建 + 右键删除）｜右侧 `CardHost` 卡面区（当前示例卡）。
- `tests/`：`tst_proto_wire`（与官方 protobuf 逐字节对账）、`tst_backend`（真 DLL 往返，2026-11-05 13:55
  实测 7 用例：牌组增删 / 调度渲染评分撤销旗帜暂停 / apkg 导出导入 / 浏览器列与搜索 / 牌组配置 /
  notetype 字段读取；2026-11-08 加第 8 条 TTS 真合成——列语音 → 写 WAV → 断言 RIFF/WAVE，
  `failures=0 skipped=0`）、`tst_api_index`（三方下标对账）、`tst_card_host`
  （真窗口 + DOM 读回，**不能离屏**）、**`tst_audio`（B11：离屏 10 槽，AV 解码 / 标记脚本 /
  消息契约 / 原生播放器，2026-11-08）**、**`tst_window_e2e`（C3：真窗口里进程内驱动 reviewer/browser，
  8 用例 6–9 秒，见 `TESTING.md`）**、`tst_ir_card` + `tst_card_ir_store`（Card IR 与侧车存储）、
  **`tst_lansync`（B8 第一刀：LAN sync v2 协议核心与 `docs/lan-sync/vectors.json` 逐字节对账，
  21 槽 = 19 条用例（含 7 条 `control*`）、0.20 秒，见 `LAN-SYNC.md`）**、
  **`tst_lansync_store`（B8 第二/三刀：互信表 §4.5 + 配对码本 §4.1 的读写规矩，34 槽 = 32 条用例
  （19 条互信表 + 13 条码本，含 5 条名字带 `control` 的用例）、1.50 秒，整表跑在 `QTemporaryDir`）**；`proto_ground_truth.py`（Python 对照）。

- `src/lansync.{h,cpp}`：**LAN sync v2 字节层**（§4.1 协商 / §4.2 信封 / §4.6 可复现 seal / §4.7 票据），
  AES-256-GCM 走 Windows CNG，HKDF/HMAC/SHA 走 Qt，不引 OpenSSL。
- `src/lansync_store.{h,cpp}`：**互信表 `TrustStore`**（§4.5）——JSON 侧车 + `QSaveFile` 原子替换，
  损坏/版本不对一律报错（**绝不**报成空表），`paired`/`first_seen` 不被地址变更重置、`manual` 来历粘住、
  重装只贴 `superseded_by` 不折叠；密钥不进设备行（对齐桌面 `device_secrets` 分表）。
- `src/lansync_paircodes.{h,cpp}`：**配对码本 `PairCodeBook`**（§4.1 服务端半边）——6 位十进制出码 +
  32B 贡献值、TTL 300s、一次性消费（`pair_invalid`/`pair_consumed`/`pair_expired`）、过期清扫；
  独立 `pair_codes.json` 侧车，与互信表分文件。

### 构建（justfile）
`backend`（cargo 编 cdylib）/ `configure`（cmake + Ninja + MSVC + Qt6.8.3）/ `compile` /
`check`（proto_wire + api_index，离屏）/ `check-backend`（真 DLL，离屏）/ `check-card`（真窗口
WebView2）/ **`check-e2e`（真窗口端到端外壳门，2026-11-05 C3）**/ **`check-audio`（B11：卡面发音，
离屏，2026-11-08）**/ `check-ir` + `check-layout`（Card IR、
Rust 布局核，2026-11-05 Codex）/ **`check-lansync`（B8 第一刀：LAN sync v2 协议核心与
`docs/lan-sync/vectors.json` 逐字节对账，2026-11-05 20:1x，见 `LAN-SYNC.md`）**/
**`check-lansync-store`（B8 第二/三刀：互信表 §4.5 与配对码本 §4.1 的落盘规矩，2026-11-05 21:2x，见 `LAN-SYNC.md`）**/
`check-all`（**`ctest` 跑全部注册的门**；门数与名单以 `ctest --test-dir out/build -N` 为准，
别在文档里手写数量——手写数字落后于实际已经发生过两次）/
`verify`（`probe` + `compile` + `check-all` + `check-layout`，实测 1m10s）。
`anki_cxx.dll` 已编好：`anki-desktop/out/rust/debug/anki_cxx.dll`（path 依赖 rslib，crt-static）。
`out/build` 已有编译产物（`anki-qt.exe` 等）；`WebView2Loader.dll` 由 configure 阶段从
`third_party/webview2-sdk/build/native/x64/` 拷入 `out/build`。

### 尚未
- 真卡 HTML `render_existing_card`（27/6）**已接**（2026-11-05 A4 第一批，复习界面走真卡渲染）。
- B4 复习 / B6 浏览器的**界面路径**已由 `just check-e2e` 在真窗口里机器断言（2026-11-05，C3）；
  仍未覆盖的是物理按键进 `AcceleratorKeyPressed` 桥那半截、菜单弹层绘制、像素（`TESTING.md`）。
- 编辑 B5 刚起步（13:55 实测 `tst_backend` 已含 `notetypeNamesAndFields` 用例，GLM 在做）；
  设置 B7 代码完成·待验证（Codex）；同步 B8 落了三刀（协议核心 + 互操作向量门 20:1x，
  互信表落盘 §4.5 20:40，配对码本 §4.1 21:2x），传输 §5 / 数据面 §6.1 / hub §6.2 / mDNS §3 / 界面仍未动，
  互信表与码本都还没接进任何界面（`TrustStore` / `PairCodeBook` 目前在 `src/` 里**零调用者**，
  只有两道门链它们）；A4 剩 sync 批次。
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
  - **B3a 显示卡片数** —— ⛔ 卡在一个事实：**这版 rslib 的 wire 面上没有「牌组队列计数」这个方法**
    （2026-11-05 19:2x 现查 `anki-desktop/out/pylib/anki/_backend_generated.py` + `proto/anki/*.proto`）：
    decks(7) 只有 `get_deck_names`(7/13) 与 `get_deck_and_child_names`(7/14)，返回的是
    `DeckNames{entries: DeckNameId{id,name}}`，**没有计数**；scheduling(13) 里最像的
    `counts_for_deck_today`(13/9) 返回 `CountsForDeckTodayResponse{new=1, review=2}`，
    那是**今日配额**、没有 learn 档、也不是队列待学数；`SearchResponse` 只有 `repeated int64 ids = 1`，
    **没有 total**（`proto/anki/search.proto:118`），想用 `deck:X is:new` 数就得把整个 id 列表拉回来自己数；
    collection.proto 这一版**没有 DbQuery 之类的 rpc**（官方桌面端是在 `pylib` 里直接跑 SQL 数出来的，
    而 `pylib/anki` 与 DB 都是本项目的禁区）。
    所以 B3a 有两条路，得先选一条：① 在 `backend/`（我们自己的 Rust cdylib，允许改）暴露一个计数门面，
    用 rslib 的 Rust API 拿 `Scheduling` 的计数，线格式仍走我们的 `run(service,method,bytes)`；
    ② 客户端按 `deck:X is:new|is:learn|is:review` 三次搜索取 `ids.Count()`，代价是 N 个牌组 ×3 次全量 id。
    ① 更对，但它要动 `backend/src/api.rs` + `src/api.h` 这对枢纽，且那颗数**不在 `_backend_generated.py` 里**，
    `tst_api_index` 的三方对账口径要先说清（自定义门面走不走同一张表）。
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
- 状态：🟢 代码完成·待验证
- 认领者：Codex
- 认领时间：2026-11-05 18:46（UTC+8）
- 独占文件：新建 `src/settings.{h,cpp}`
- 共享文件：`src/main.cpp`（仅添加设置入口和对话框调用）
- 完成标准：提供可打开的设置对话框，偏好值持久化并能即时应用；不触碰 B3a 牌组计数逻辑。
- 说明：已实现主题选择与删除确认开关，偏好写入用户级 QSettings；`just compile` 成功。未做测试或真实窗口手动验证。

#### B8 · 同步（LAN sync 的 C++ 侧）
- 状态：🟡 前四刀已完成并验证（2026-11-05 21:1x，Qoder agent。协议核心 + 互操作向量门 + 互信表落盘 +
  配对码本 + 配对会话编排；门的可红性四刀都有实测；传输 / 数据面 / 界面另开刀）。认领：2026-11-05 19:55（UTC+8）
- 认领者：Qoder agent
- 独占文件：新建 `src/lansync.{h,cpp}` + `src/lansync_store.{h,cpp}` + `src/lansync_paircodes.{h,cpp}` +
  `src/lansync_pairing.{h,cpp}` + `tests/tst_lansync.cpp` + `tests/tst_lansync_store.cpp` +
  `tests/tst_lansync_pairing.cpp` + `docs/anki-qt/LAN-SYNC.md`
- 共享文件：`CMakeLists.txt` **只在末尾追加** `anki_lansync` 静态库与 `lansync` / `lansync_store` /
  `lansync_pairing` 三道门（不动 `anki_core` 那行、不动第 56 行 Codex 在改的 `add_executable(anki-qt …)`）；
  `justfile` 追加 `check-lansync` / `check-lansync-store` / `check-lansync-pairing`
- 依赖：A4 + 网络（**前四刀不需要**：三道门都纯离屏，状态层整表跑在 `QTemporaryDir` 上）
- 说明：Python 侧 `anki-desktop/lan_sync/` 已做引擎与设备表；C++ 侧需重做客户端。
  规格 `docs/lan-sync/SPEC-v2.md` §4.1/§4.2/§4.5/§4.6/§4.7，权威向量 `docs/lan-sync/vectors.json`
  （生成器 `anki-desktop/tools/lansync_vectors.py`，两端各自重算必须逐字节一致）。
- 完成标准（第一刀）：HKDF/AES-256-GCM/HMAC/定序/信封/pair-QR 全部由**第三份实现**（C++）重算出
  与 `vectors.json` 相同的字节，且门带 control（改 AAD 分隔符、改定序、改票据转义、改 route 都会红）。
- 第一刀交付：门名 `lansync`（offscreen，`just check-lansync`），`tests/tst_lansync.cpp` **全绿**
  （`-o rep.xml,junitxml` 读回 `tests=21 failures=0`——21 是 QTest 的槽数，含 `initTestCase`/`cleanupTestCase`，
  真用例 19 条，其中 7 条 `control*`；读数靠自己落盘的文件，不是靠管道里的空 stdout）。AES-GCM 走
  Windows CNG（`bcrypt.lib`），HKDF/HMAC/SHA 走 Qt —— 没引 OpenSSL，出包链没有新 dll。
  实现细节与取证纪律都写在 `docs/anki-qt/LAN-SYNC.md`。
- 可红性实测（权威向量是三方共享规格，不许为自证改它，所以走**重编**）：用 ninja 原样吐出的
  编译/链接命令，只换 `-DANKI_QT_LANSYNC_VECTORS` 指向的文件，产物落 `%TEMP%\lansync-redctrl\`。
  逐字节相同的副本 → `21 passed, 0 failed`；把 `kid` 末位 `6d77a43d`→`6d77a43e`（3 处）→
  **`19 passed, 2 failed`**，红的正是 `kidAndSecurityCodeMatchVectors()` 与 `sealedEnvelopeMatchesVectors()`。
  两轮源码/命令完全一致，唯一变量是那份 JSON。事后回读 `docs/lan-sync/vectors.json` 的 SHA-256
  = `29E60BE8…D431`，与动手前相等 → 权威文件没被碰过。
- 第二刀交付：门名 `lansync_store`（offscreen，`just check-lansync-store`），
  `tests/tst_lansync_store.cpp` 全绿（`tests=21 failures=0` = init + cleanup + **19 条真用例**，
  含 4 条 `control*` 与 3 条自带正腿的用例）。落的是 `TrustStore`（`src/lansync_store.{h,cpp}`）：
  JSON 侧车 + `QSaveFile` 原子替换，`load()` 把「文件不存在 / 空文件 / 半截 JSON / 版本不认识 /
  行缺 `peer_id`」四种情况分成四种返回，损坏**绝不**报成空表（报成空表 = 静默清空用户的配对历史）。
  §4.5 的每条规矩各有一条用例钉住，对应表写在 `LAN-SYNC.md`「互信表」一节。
  密钥不进设备行（照桌面 `device_secrets` 分表的意图），删除设备连密钥一起删。
- 第二刀的红腿是**真红出来的**：第一次跑 19 槽红 2 条，回读 SPEC 后确认**两条都是我的期望写错**
  （封顶算术自己前后矛盾；把「重复地址不许挪队首」当成了 §4.5 的要求——那两行只写了「新地址在前、最多 8 个」）。
  处理是改测试并把重复排序显式钉成本端选择（LRU），而不是改实现去迎合我的错觉。
- **对 §7 的偏离（已声明，等口径）**：§7 给桌面写的是 `<profile>/lansync/sync.db`（SQLite + 六张表），
  本刀落的是 JSON 侧车且只覆盖 `devices`/`device_secrets` 的语义；第三刀把 `pair_codes` 也做成了
  独立 JSON 侧车（`pair_codes.json`），`meta`/`sync_log`/`config` 仍未做。
  这些表不参与跨端字节对账，协议不受影响；代价是 cppqt6 读不了 PyQt6 那份 `sync.db`，
  且真换 SQLite 要给 dist 多带 `QtSql` + `qsqlite.dll`。已同步 `docs/lan-sync/CHANGELOG.md`。
- 第三刀交付：`src/lansync_paircodes.{h,cpp}` 的 `PairCodeBook`（§4.1 服务端半边）——
  `generateCode()`（6 位十进制，拒绝采样去偏）/ `generateContribution()`（32B）/
  `issue()`（TTL 300s，`code_exists` 拒绝覆盖）/ `take()`（错码与不存在同答 `pair_invalid`；
  已消费先于过期答 `pair_consumed`；`now > expires_at` 删行后答 `pair_expired`；成功先落盘
  `consumed=true` 再交贡献值）/ `expire()`（只删 `expires_at < now`，无改动不碰文件）。
  13 条用例加进 `lansync_store` 门（门数仍是 9），`tests=34 failures=0`。
  红腿实测：控制副本 34/0，把 `>` 改成 `>=` 的 mutant 34/**2**，红的恰好是两条边界用例；
  源文件 SHA-256 事先事后相等。
- 第四刀交付：`src/lansync_pairing.{h,cpp}`（门名 `lansync_pairing`，`tests=11 failures=0`
  = init + cleanup + **9 条真用例**）。`PeerInfo` 与桌面 `protocol.py:57-101` 同字段、吃 v1 别名、
  `protocol<2` 收窄；`PairingSession` 四步 `begin` / `makeCommit` / `handleCommit` / `finishCommit`。
  **顺序是全部理由**：`take()` 排在解包与 `peer_info` 解析之前，畸形信封 / `decrypt_failed` /
  `bad_peer_info` 都会烧码（同码再来只得 `pair_consumed`），错码不烧活码。
  双端用同一份 C++ 的两半 API 走完配对，比较两根互信表的 `secret_hex` / kid / 安全码；
  响应里的 `security_code` 被注入 `"dead"` 也不采信，一律本端重算。
  `added_via` 展示端 `pair` / 输入端 `manual`，`endpoints` 留空（地址归传输层）。
  红腿：control（源码逐字节相同）11/0；mutant（take 挪到解包后）11/**3**，红的正是三条顺序用例；
  共享源文件 SHA-256 事先事后相等。
- 未做（留给后续刀）：HTTP 路由与传输（§5，含 `/pair/begin` 的 127.0.0.1 限制、错误码→状态码映射、
  429 限流）、`apkg` 数据面（§6.1，核心侧 `envelopeUrlSafeHeader` 已备好）、hub（§6.2）、mDNS 发现（§3）、
  界面（二维码显示 / 扫描 / 安全码并排核对浮条）、把互信表 / 码本 / 会话接进 `anki-qt.exe`
  （`PairingSession` 是 `TrustStore` 与 `PairCodeBook` 的第一个调用者，但目前只在测试里，
  生产代码仍零调用者）、§7 剩下的 `meta`/`sync_log`/`config`。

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

#### B11 · 卡面发音（[sound:] / ▶ 重播 / TTS；计划外补充，2026-11-08）
- 状态：✅ 已完成并验证（2026-11-08，Qoder agent。真库副本上量到设备峰值；`audio` 门 10 槽 +
  `tst_backend` 的 TTS 真合成槽；`window_e2e` 补缺文件断言；`just verify` 11/11 绿）
- 协议（已核实）：`extract_av_tags`=27/3（ExtractAvTagsRequest{text=1, question_side=2} →
  ExtractAvTagsResponse{text=1, repeated AVTag av_tags=2}；AVTag{oneof sound_or_video=1, TTSTag tts=2}；
  TTSTag{field_text=1, lang=2, repeated voices=3, speed=4 float, other_args=5}）；
  `all_tts_voices`=27/1（TtsVoice{id=1,name=2,language=3,optional available=4}）；
  `write_tts_stream`=27/2（path=1, voice_id=2, speed=3 float, text=4）。
- 落在：`src/sched_codec.{h,cpp}`（`appendFloat` fixed32 + 三个编解码）、`src/anki_backend.{h,cpp}`、
  `src/audio_player.{h,cpp}`（QMediaPlayer/QAudioOutput + 按序队列 + TTS 缓存）、
  `src/card_host.{h,cpp}`（`cardAudioMarkersScript()` + `add_WebMessageReceived` 桥）、
  `src/reviewer.{h,cpp}`（R/F5、牌组配置 23/26、底栏提示）、`src/browser.{h,cpp}`（预览面同一条腿）、
  `src/deckoptions.{h,cpp}`（读 23/26）、`CMakeLists.txt`（Qt6 Multimedia + Concurrent，`audio` 门）。
- 未做：句尾/整句 TTS 的 `other_args` 透传（目前只发空）、视频 AVTag（`sound_or_video` 只处理 sound 一侧，
  卡片里没有视频素材）、真机上「无语音」时的语音选择界面（现在只报不可用）。

#### B12 · 统计窗口（Review Heatmap + True Retention 插件移植；知名 Anki 插件移植系列，2026-11-16）
- 状态：🟢 代码完成·待验证（2026-11-16，ZCode agent。`stats` 门 5 槽全绿、`just verify` 12/12 门 +
  布局核 10+3+1；剩真窗口手点：统计按钮 → 热力图/保持率表渲染、按年切换、hover）
- 认领者：ZCode agent
- 认领时间：2026-11-16（UTC+8）
- 独占文件：`src/stats_codec.{h,cpp}` + `src/stats.{h,cpp}` + `tests/tst_stats.cpp`（新文件）
- 共享文件：`src/api.h` + `backend/src/api.rs`（stats(43) 常量，tst_api_index 已补对账行）、
  `src/anki_backend.{h,cpp}`（statsGraphs/cardStats 门面）、`src/main.cpp`（「统计」按钮）、
  `CMakeLists.txt`（anki_core 加 stats_codec.cpp；exe 加 stats.cpp；末尾追加 `stats` 门）、
  `justfile`（追加 `check-stats`）
- 协议（已核实 `proto/anki/stats.proto` + `rslib/src/stats/graphs/*`）：`graphs`=43/2
  （GraphsRequest{search=1, days=2}，days=0 即全量 revlog；GraphsResponse.reviews.count 的键是
  **相对当前调度日**的天数（0=今天，负=过去；reviews.rs），true_retention=15、today=4、
  rollover_hour=10、fsrs=13）；`card_stats`=43/0（CardStatsResponse：added/first_review/due_date/
  interval/ease(‰)/reviews/lapses/average_secs/total_secs/memory_state/retrievability/revlog）；
  `get_review_logs`=43/1（本刀只加常量，未消费）。
- **口径事实**（写测试用）：today.answer_count 含 learning 档（today.rs）；True Retention 只数
  kind=Review 或上一间隔≥1 天的回答（retention.rs），所以**新卡首答不进保持率表**。
- 完成标准：统计窗口（热力图按年切换 + sqrt 蓝阶 + hover 日期；保持率表 今天/昨天/本周/本月/今年/全部
  × 年轻/成熟/合计）+ `stats` 门绿 + `just verify` 全绿；真窗口手点另记。

#### B13 · 复习底栏增强（Advanced Review Bottom Bar 移植；2026-11-16）
- 状态：🟢 代码完成·待验证（2026-11-16，ZCode agent。tst_backend `buryRoundTrip` 钉埋卡往返
  （实测 bury_or_suspend_cards(BURY) 记 **SchedBuried(-2)**，非复习器的 UserBuried(-3)）；verify 13/13）
- 认领者：ZCode agent
- 认领时间：2026-11-16（UTC+8）
- 落在：`src/reviewer.{h,cpp}`（meta 行新增 `reviewCardInfo` 标签——当前卡 间隔/难易度/复习次数，
  cardStats(43/0) 每卡一次；更多菜单加 埋卡 + 卡片信息…）、`src/sched_codec.{h,cpp}`
  （encodeBuryCard/encodeCardIdList/encodeBuryCardList）、`src/anki_backend.{h,cpp}`（buryCard/suspendCards/
  unsuspendCards/buryCards）、`tests/tst_backend.cpp`（buryRoundTrip 槽）
- **注意**：答案按钮的下档间隔预览 B4 早就有了（`schedulingIntervalLabel`），本刀不重复。

#### B14 · 复习中卡片信息（Card Info during Review 移植；2026-11-16）
- 状态：🟢 代码完成·待验证（2026-11-16，ZCode agent。数据层由 `stats` 门 cardStats 往返覆盖
  （对话框只是该 payload 的渲染器，不另立假门）；真窗口手点：浏览器「卡片信息…」按钮 → 摘要+复习历史表）
- 认领者：ZCode agent
- 认领时间：2026-11-16（UTC+8）
- 独占文件：`src/cardinfo.{h,cpp}`（CardInfoDialog：QFormLayout 摘要 + 复习历史表，间隔格式走
  `ankodec::intervalLabel` 共享助手）
- 共享文件：`src/browser.{h,cpp}`（预览区「卡片信息…」按钮，随 m_flip 显隐）、
  `src/reviewer.{h,cpp}`（更多菜单入口，随 B13）、`CMakeLists.txt`（exe + tst_window_e2e 源列表加 cardinfo.cpp）
- 单位口径（已核实 rslib card.rs）：StatsRevlogEntry.time 是**秒**（millis revlog id 换算）、
  interval/last_interval 是秒（learning=秒长、review=天×86400）、button_chosen 是 DB 惯例 1–4。

#### B15 · AnkiConnect 本地 HTTP API（移植；2026-11-16）
- 状态：🟢 代码完成·待验证（2026-11-16，ZCode agent。`ankiconnect` 门 7 槽全绿——真 dll+真 socket
  往返（动作子集/畸形输入 200+error/旧版本拒绝/媒体落盘），verify **13/13** 门全绿；
  剩真窗口手点：设置开关、Yomichan 连通）
- 认领者：ZCode agent
- 认领时间：2026-11-16（UTC+8）
- 独占文件：`src/ankiconnect.{h,cpp}`（AnkiConnectServer：QTcpServer 127.0.0.1:8765，QJsonDocument
  出入，CORS 头 + OPTIONS 预检，GET / 欢迎页）+ `tests/tst_ankiconnect.cpp`
- 共享文件：`src/api.h`+`backend/src/api.rs`（search_notes=29/2、get_note=25/6、tags 45/1,7,8、
  media 41/2 六个新常量，tst_api_index 对账行已补）、`src/sched_codec.{h,cpp}`（CardFullData/
  NoteData/encodeNoteIdsAndTags/encodeAddMediaFile/encodeNoteId/decodeStringList）、
  `src/anki_backend.{h,cpp}`（addNote 返回值改 qint64=noteId（AddNoteResponse{note_id=2} 与
  OpChangesWithId 同 wire 形状）+ searchNotes/note/cardFull/allTags/addNoteTags/removeNoteTags/
  storeMediaFile/批量 suspend/unsuspend/bury）、`src/settings.{h,cpp}`（api/ankiConnectEnabled 默认开、
  api/ankiConnectPort 默认 8765）、`src/main.cpp`（startAnkiConnectServer：启动即起、设置接受后重启、
  失败只进状态栏）、`CMakeLists.txt`/`justfile`（`ankiconnect` 门）
- 动作子集（24 个）：version/requestPermission/deckNames(AndIds)/modelNames(AndIds)/modelFieldNames/
  modelFields/findCards/findNotes/cardsInfo/notesInfo/addNote/addNotes/addTags/removeTags/getTags/
  suspend/unsuspend/bury/getEaseOfCards/cardsToNotes/storeMediaFile + sync（明确报不支持）；
  version>6 或 <6 都拒绝；仅监听 127.0.0.1。
- **测试踩坑记录**（写下来给后来者）：① prost 编 map entry 时 key=0 整个省略——真实
  GraphsResponse 的 day-0 桶没有 key 字段，解码器必须把缺 key 当 0；② QTest 的 socket 等待循环
  不能在 connectToHost 完成前用 `state != ConnectedState` 判退出（第一轮就 break，全程 0 字节）；
  ③ `Connection: close` 的正常收尾会带 RemoteHostClosedError，当成 abort 会跳过最后一次
  bodyComplete；④ **测试的 collectionDir() 辅助函数别调两次**——它带着 removeRecursively()，
  第二次调用会把刚写进去的 media 文件夹连同后端正开着的收集一起清（open 文件因 sharing violation
  幸存，所以现场看起来是「媒体写丢了」）。
- **2026-11-16 真程序只读冒烟**（Qoder agent）：`out/build/anki-qt.exe`（Qt bin 进 PATH）起真库，
  `curl 127.0.0.1:8765` 实测 `version`→`{"error":null,"result":6}`、`deckNames` 回真实牌组列表、
  `findCards deck:Bank` 回真实卡 id 列表、未知动作回 `unsupported action: noSuchAction` 错误信封；
  跑完按 PID 收尾。写动作与设置开关仍只由 `ankiconnect` 门覆盖，Yomichan 实际连通未验。
- **2026-11-18 GUI 写路径探针 + 一个真 bug 修复**（ZCode agent）：一次性收集目录起 exe，curl 全链路
  写探针——`modelNames`/`modelFieldNames`（zh-CN 库：问答题→正面/背面）、`addNote`（含 `\uXXXX` 转义
  中文字段，note id 返回）、`findCards deck:` 命中、`cardsInfo`/`notesInfo` 字段中文无损、`cardsInfo`
  收到 note id 时按上游语义报「No such card」（cardsInfo 吃**卡 id**，不是 note id）。探针抓出真 bug：
  **addNote 的 tags 参数没生效**（add_note 线格式不携带 tags）→ 桥内改为建卡成功后走 addNoteTags(45/7)，
  `tst_ankiconnect` 补断言钉住后门复绿；GUI 复测 `findNotes tag:`/`getTags` 命中。主窗口
  PrintWindow 截图确认「统计」按钮就位（%TEMP%\anki-gui-probe.png），探针进程已按 PID 收尾、
  一次性收集目录已删。
- **Android 端（Anki Plus，2026-11-18）**：`AnkiDroid/.../pages/AnkiConnectDispatcher.kt`（suspend 纯
  逻辑，`withCol` 驱动 libanki）+ `AnkiConnectServer.kt`（NanoHTTPD 127.0.0.1:8765 +
  AnkiConnectManager 单例，DeckPicker onCreate 起 / onDestroy 停，设置开关+端口即时重启生效）；
  动作子集与桌面一致（addNote 同样建缺失牌组；storeMediaFile 走 protobuf ByteString）。设置项在
  高级→插件（`values/preferences.xml` 键 + `10-preferences.xml` 标题 + `values-zh-rCN` 翻译）。
  Robolectric 门 `AnkiConnectDispatcherTest` **8/8 绿**（`just test pages.AnkiConnectDispatcherTest`；
  `just test` 自动加 `com.ichi2.anki.` 前缀，子包测试要传完整后缀）；`just verify` 绿。跑测试前
  ImageOcclusionViewModelTest 的两处预置编译错误已被并行会话修掉（未提交），测试源集才得以编译；
  并行会话还向本门补了 `emptyIdListsAreRejectedLikeDesktop` / `storeMediaFileReturnsTheStoredName`
  两槽（8 槽中含此 2）。storeMediaFile 桌面门覆盖、Android 门未覆盖（内存收集模式的 media 目录语义
  不同）。

#### B16 · 双链（[[卡片id]] wikilink；2026-11-16）
- 状态：✅ 已完成并验证（2026-11-16，Qoder agent）
- 认领者：Qoder agent
- 认领时间：2026-11-16（UTC+8）
- 设计：字段原文存 `[[卡片id]]`（纯数字；`[[id|别名]]` 可选），**渲染期**由卡面脚本换成
  `<a class="qt-cardlink">`，点击 postMessage `{type:'anki-cardlink',cardId}` → 宿主开
  CardInfoDialog。不碰 rslib/DB/字段原文。快捷操作：复习更多菜单与浏览器「复制卡片链接」
  （剪贴板 `[[id]]`）；CardInfoDialog 加「回链」区（`searchNotes("re:\"\\[\\[id(\\|[^\\]]*)?\\]\\]\"")`
  → `searchCards("nid:…")`，点击跳该卡信息）；AddNoteDialog 加「插入卡片链接…」搜索对话框。
  安卓端对应改造在 anki-droid（现有 [[标题]] wikilink 保留，数字 id 优先判为卡片链接）。
- 独占文件：`src/cardlink.{h,cpp}`（新：消息解码+回链查询纯逻辑）、`tests/tst_cardlink.cpp`（新门）
- 共享文件（改前已在此登记）：`src/card_host.{h,cpp}`（链接脚本+decode）、`src/reviewer.cpp`
  （注入+菜单+点击）、`src/browser.cpp`（预览注入+复制链接+点击）、`src/cardinfo.{h,cpp}`（回链区）、
  `src/editor.{h,cpp}`（插入链接）、`CMakeLists.txt`/`justfile`（新门）
- 完成标准：`cardlink` 门绿 + `just verify` 全绿 + docs 同步。
- 实测（2026-11-16）：`cardlink` 门 **9/9**（junitxml：tests=9 failures=0 errors=0 skipped=0），
  含真 WebView2 里 64 位 id（1793887430884）DOM→点击→postMessage→解码全链路、真后端回链往返
  （plain/别名命中、更长 id 与自笔记排除、无人引用的卡回链为空）。`just verify`：探针 PASS、
  **14/14** CTest 门全绿（106s）、native-layout 全绿。
  红灯记录（门两次抓住真缺陷，非夹具问题）：①`re:` 值未加引号时 `( ) |` 被搜索解析器当运算符，
  rslib 正则解析报错 → 值必须整体加引号（`re:"…"`，unescape_quotes 只转 `\"`，反斜杠保留）；
  ②测试里 `"[[%19]]".arg(id)` 的 `%19` 被 QString::arg 当成 19 号占位符整体替换，
  「更长 id」控制臂变成了第三条 plain 链接（3≠2）→ 显式拼接 id+9。

#### B16b · 双链（[[笔记名]] 笔记级 wikilink；2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，WorkBuddy agent，从 anki-gpui 回迁）
- 认领者：WorkBuddy agent
- 认领时间：2026-11-30（UTC+8）
- 设计：字段原文写 `[[笔记首字段]]`（`[[首字段|别名]]` 可选）；解析在 `src/notelink.cpp`，
  **纯数字目标排除**（B16 的 `[[卡片id]]` 优先），按大小写不敏感去重。图谱靠 Anki 原生搜索：
  出链 = 目标首字段与标题精确匹配（大小写不敏感）；回链 = 来源字段里真的存在指向本标题的双链。
  复习器「更多」菜单「双链关系…」打开面板（`当前笔记 → 目标` / `目标 → 当前笔记` / 互链），点节点
  沿链路继续走并可返回；卡面脚本把标题双链变成 `<a class="qt-notelink">`，点击 postMessage
  `{type:'anki-notelink',title}`，宿主按标题反查笔记并打开面板（复习器 + 浏览器都注入）。
  AddNoteDialog「插入笔记双链…」按标题搜索插入 `[[标题]]`。字段原文、DB schema、rslib 均不动。
- 独占文件：`src/notelink.{h,cpp}`（新）、`tests/tst_notelink.cpp`（新门）
- 共享文件（改前已在此登记）：`src/reviewer.{h,cpp}`（菜单 + 消息 + 脚本注入）、
  `src/browser.cpp`（脚本注入 + 消息）、`src/editor.cpp`（插入双链）、`CMakeLists.txt`（新门）
- 完成标准：`notelink` 门绿 + `window_e2e` 新槽绿 + `just verify` 全绿 + docs 同步。
- 实测（2026-11-30）：`notelink` 门 **7/7**（真 dll 出链/回链、真 WebView2 DOM→点击→postMessage→
  解码全链路）；`window_e2e` **18/18**；`just check-all` **19/19** 门全绿。

#### B30 · 保存搜索 + 搜索历史（2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，WorkBuddy agent，从 anki-gpui 回迁）
- 认领者：WorkBuddy agent
- 认领时间：2026-11-30（UTC+8）
- 设计：**保存搜索**存在集合的 config 表里，键名就是官方的 `savedFilters`——桌面客户端、安卓版和
  anki-qt 看到的是同一批，同步时也一起走。读走 `get_all_config`（9/4）而不是
  `get_config_json`（9/0）：后者在键不存在时报错，而「还没保存过」是正常状态。
  写走 `set_config_json`（9/1），`undoable=false`（保存搜索不进撤销栈）。
  覆盖同名要先问一句（官方也是这个规矩，直接覆盖会让用户丢搜索）。
  **搜索历史**只留在本机偏好里，不进集合、不参与同步：最近使用优先，最多 30 条，
  同一查询再次搜索会移到最前，去重忽略大小写（Anki 搜索本身不区分大小写）。
  浏览器顶栏加两个下拉：「已保存搜索」（每条一个子菜单：应用 / 删除 + 「保存当前搜索…」）
  与「最近搜索」（+「清空搜索历史」）。
- 独占文件：`src/savedsearch.{h,cpp}`（新）、`tests/tst_savedsearch.cpp`（新门）
- 共享文件（改前已在此登记）：`src/api.h` + `backend/src/api.rs`（config 服务常量，三处同步）、
  `src/proto_wire.h`（加 `appendBytes`，bytes 字段不能走 UTF-8 转换）、
  `src/browser.{h,cpp}`（两个菜单 + 保存对话框 + `search()` 入口）、
  `src/main.cpp`（标签 chip 触发的搜索改走 `search()`，进历史）、
  `tests/tst_api_index.cpp`（加 config 三方对账条目）、`CMakeLists.txt`（新门）
- 完成标准：`savedsearch` 门绿 + `window_e2e` 新槽绿 + `just verify` 全绿 + docs 同步。
- 实测（2026-11-30）：`savedsearch` 门 **7/7**（真 dll 往集合 config 写进去再读回来、同名覆盖、
  删除、空名/空查询拒绝、删不存在的键不算错、历史 30 条上限 + MRU + 大小写去重 + 空查询不记）；
  `window_e2e` **19/19**；`just check-all` **20/20** 门全绿。
- 坑：`unique_ptr<QSettings>` 放在头文件里而 QSettings 只有前向声明 → MSVC 报
  C2338 "can't delete an incomplete type"。`QSettings` 不可拷贝，所以不能按值传参，
  构造时直接 `make_unique<QSettings>(org, app)`。

#### B31 · 搜索构造器（2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，从 anki-gpui 回迁；收尾由接管 agent 补完）
- 设计：C++ 只编 JSON 搜索树，`SearchNode` 与最终搜索串都由 rslib 生成，转义/旗标归一化只有一处实现。
  浏览器「搜索构造器」对话框：挑条件类型与连接方式（并且/或者）、可否定，实时预览搜索串。
  协议：`anki_build_search_string_json`（JSON 树 → `generic.String`），返回体读 field 1。
- 独占文件：`src/searchbuilder.{h,cpp}`（新）、`tests/tst_searchbuilder.cpp`（新门）、
  `docs/anki-qt/SEARCH-BUILDER.md`（JSON 形状协议）
- 共享文件（已登记）：`src/anki_backend.{h,cpp}`（dlsym + `generic.String` 解码）、
  `src/api.h` + `backend/src/api.rs`（`SVC_SEARCH` / `SEARCH_BUILD_SEARCH_STRING`）、
  `backend/src/search_dsl.rs` / `lib.rs`、`src/browser.{h,cpp}`（入口 + 菜单按钮）、
  `tests/tst_api_index.cpp`（三方对账条目）、`CMakeLists.txt` / `justfile`（门）
- 完成标准：`searchbuilder` 门绿 + `tst_api_index` 对账绿 + 全量重链通过 + docs 同步。
- 实测（2026-11-30）：`searchbuilder` 门 **13/13**（纯 JSON 形状 + 真 dll：`deck:Default`、
  `tag:todo`、`is:due`、字段 `*` 转义为 `a\*b`、否定 `-deck:Default`）；`api_index` 通过。
- 坑：① `QJsonArray::fromList` 在 Qt6 不存在（原 WIP 编译失败）→ 手建 `QJsonArray` 逐项 append；
  ② `buildSearchString()` 把 protobuf 回复当 UTF-8，预览带出 `0x0A`/长度前缀 → 用 `ankiwire::Reader`
  读 field 1。

#### B32 · 复习器笔记级动作（2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，从 anki-gpui 回迁）
- 设计：整条笔记的动作——标记（集合 `marked` 标签）、埋藏、暂停（可恢复）、设置到期日。
  对齐 gpui 的 `*` / `=` / `!` / Ctrl+Shift+D；埋藏/暂停用 `bury_or_suspend_cards` 的 `note_ids`
  臂（作用于该笔记所有卡），恢复用 13/12，到期日用 45/7。
- 独占文件：`src/reviewactions.{h,cpp}`（新）、`tests/tst_reviewactions.cpp`（新门）
- 共享文件（已登记）：`src/reviewer.{h,cpp}`（「更多」菜单项 + 实现）、
  `src/sched_codec.{h,cpp}`（`encodeBuryOrSuspendNote`）、`CMakeLists.txt` / `justfile`（门）
- 完成标准：`reviewactions` 门绿 + 全量重链通过。
- 实测（2026-11-30）：`reviewactions` 门 **8/8**（真 dll 一次性集合：标记读写、`marked` 标签大小写与
  子串边界、笔记级埋藏 → 队列 -2、暂停/恢复整条笔记所有卡、非法笔记报错不静默）。

#### B43 · 复习器 V / Shift+V 录音回放（2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，从 anki-gpui 回迁）
- 设计：`Shift+V` 录制本人口述（PCM WAV，停止后立即回放），`V` 重播最近录音；
  录音器无麦克风时只报错不阻塞复习，临时文件写在系统 temp 并在下次录制前清理。
- 独占文件：`src/voice_recorder.{h,cpp}`
- 共享文件（已登记）：`src/audio_player.{h,cpp}`（`playFile`）、`src/reviewer.{h,cpp}`、
  `src/reviewshortcut.cpp`、`CMakeLists.txt`、`tests/tst_audio.cpp`、
  `tests/tst_reviewshortcut.cpp`、`tests/tst_window_e2e.cpp`
- 完成标准：`audio` / `reviewshortcut` / `window_e2e` 门绿 + 全量重链通过。
- 实测（2026-11-30）：`audio` 全槽通过（含绝对路径回放与 WAV 头）；全量 CTest 24/24。

#### B44 · 笔记编辑富交互与浏览器批处理（2026-12-01）
- 状态：✅ 已完成并验证（2026-12-01）
- 设计：新增笔记接入标签输入（原生 `complete_tag` 尾词补全）、F3 媒体导入、F5 录音导入
  （`VoiceRecorder` → 媒体库 → `[sound:]`）、Ctrl+V 剪贴板图片（`storeMediaFile` → `<img>`）、
  `note_fields_check` 空首字段拦截（重复/Cloze 状态不阻断）、本次会话「最近添加」列表；
  保存改走 `add_note` 并携带标签。编辑笔记增加标签行，保存仍走 `update_notes`。
  浏览器改为多选（ExtendedSelection），新增「批量操作」：暂停/恢复/埋藏卡片、批量加/移标签、
  删除选中笔记（卡片→note 映射后 `remove_notes`）。
- 独占文件：`tests/tst_editor.cpp`
- 共享文件：`src/api.h`、`backend/src/api.rs`、`tests/tst_api_index.cpp`（media 41/3、notes 25/11、tags 45/10）、
  `src/sched_codec.{h,cpp}`、`src/anki_backend.{h,cpp}`（`addNoteWithTags`/`addMediaFromPath`/
  `noteFieldsCheck`/`completeTag`）、`src/editor.{h,cpp}`、`src/browser.{h,cpp}`、`CMakeLists.txt`（`editor` 门）
- 关键修复：空字段曾因 `appendString` 跳过而被丢掉，导致字段数组错位、`add_note` 字段数校验失败；
  `add_note` / `update_notes` / `note_fields_check` 改用 `appendBytes` 保留空字段。
- 完成标准：`editor` 门绿 + 全量 CTest 全绿。
- 实测（2026-12-01）：`editor` 门 2 条用例通过（空字段线编码、真实 dll 的加标签笔记 +
  EMPTY/DUPLICATE 校验 + 媒体导入 + 标签补全）；全量 CTest **25/25**；`check-layout` 与 `anki-probe` 通过。

#### B45 · CSV 导入导出（2026-12-01）
- 状态：✅ 已完成并验证（2026-12-01）
- 设计：浏览器工具条新增「CSV」菜单——导入 CSV、导出笔记 CSV、导出卡片 CSV。导入先用
  `get_csv_metadata`（39/5）让后端嗅探分隔符/HTML/列映射，把返回的 `CsvMetadata` 原样塞进
  `import_csv`（39/6），shell 不复制字段映射；完成后提示新增/更新/重复/冲突条数并刷新搜索。
  导出走 `export_note_csv`（39/7，带 HTML/标签/牌组/笔记类型、无 GUID）与
  `export_card_csv`（39/8），`ExportLimit` 固定为 `whole_collection`（空子消息），返回行数。
- 独占文件：`tests/tst_csv.cpp`
- 共享文件：`src/api.h`、`backend/src/api.rs`、`tests/tst_api_index.cpp`（39/5–39/8）、
  `src/sched_codec.{h,cpp}`（`encodeCsvMetadataRequest`/`encodeImportCsvRequest`/
  `encodeExportNoteCsvRequest`/`encodeExportCardCsvRequest`）、`src/anki_backend.{h,cpp}`
  （`csvMetadata`/`csvMetadataFor`/`importCsv`/`exportNoteCsv`/`exportCardCsv`）、
  `src/browser.{h,cpp}`、`CMakeLists.txt`（`csv` 门）
- 关键点：导出文件的列顺序为 guid/notetype/deck/字段…/tags，头部用 `#notetype column`、
  `#tags column` 等指令；导入不指定 notetype/deck 时由这些指令决定，任一覆盖参数都会把
  元数据列降级成普通字段列并造成字段错位，因此界面导入保持“只传 path”。
- 完成标准：`csv` 门绿 + 全量 CTest 全绿。
- 实测（2026-12-01）：`csv` 门 2 条用例通过（四个请求的线格式、A 集合导出→B 空集合导入后
  按首字段可搜到、标签列保留）；全量 CTest **26/26**。

#### B46 · 双链加固（2026-12-01）
- 状态：✅ 已完成并验证（2026-12-01）
- 设计：优先补齐双链可用性——① 卡面脚本只把“纯数字”目标让给 `[[卡片id]]`，
  `[[2026 计划]]` 这类以数字开头的标题恢复为可点笔记双链（此前被正则首字符规则误伤，
  与 `noteLinkTargets` 语义不一致）；② 编辑既有笔记的 `EditNoteDialog` 增加
  「插入卡片链接…」「插入笔记双链…」并记住最后聚焦字段，和新增笔记对话框对齐；
  ③ 浏览器工具条增加「双链关系…」按钮，作用于选中行（无选中时用当前预览卡片）；
  ④ 双链面板支持双击/回车沿链路跳转，插入双链选择器默认选中第一条结果。
- 独占文件：无
- 共享文件（已登记）：`src/notelink.{h,cpp}`、`src/editor.{h,cpp}`、`src/browser.{h,cpp}`、
  `tests/tst_notelink.cpp`、`tests/tst_window_e2e.cpp`
- 完成标准：`notelink` / `window_e2e` / `editor` 门绿 + 全量 CTest 全绿。
- 实测（2026-12-01）：`notelink` 的卡面槽改为 3 条链接（新增 `[[2026 计划]]` 锚点断言）；
  `window_e2e` 断言编辑对话框两个双链入口存在；全量 CTest **26/26**。

#### B47 · 集合维护与媒体工具（2026-12-01）
- 状态：✅ 已完成并验证（2026-12-01）
- 设计：浏览器工具条新增「维护」菜单，补齐 gpui 的集合维护侧：
  ① 检查媒体（`check_media` 41/1），报告未使用/缺失文件，可选择把未使用文件移入媒体回收站
  （`trash_media_files` 41/4）；② 清空/还原媒体回收站（41/5、41/6）；
  ③ 检查数据库（`check_database` 3/6），列出问题；④ 查找并删除空卡片
  （`get_empty_cards` 27/5 → `remove_cards` 5/2，删除前确认，可撤销）；
  ⑤ 立即备份（`create_backup` 3/2，`force=true`、`wait_for_completion=true`，再
  `await_backup_completion` 3/3 兜底）；⑥ 打开媒体文件夹。
- 独占文件：`tests/tst_maintenance.cpp`
- 共享文件（已登记）：`src/api.h`、`backend/src/api.rs`、`tests/tst_api_index.cpp`
  （3/2、3/3、3/6、5/2、27/5、41/1、41/4、41/5、41/6）、`src/sched_codec.{h,cpp}`
  （`encodeCreateBackupRequest`/`decodeCheckDatabase`/`decodeCheckMedia`/`decodeEmptyCards`/
  `encodeRemoveCardsRequest` 等）、`src/anki_backend.{h,cpp}`（`checkDatabase`/`createBackup`/
  `awaitBackupCompletion`/`checkMedia`/`trashMediaFiles`/`media trash`/`emptyCards`/`removeCards`）、
  `src/browser.{h,cpp}`、`CMakeLists.txt`（`maintenance` 门）
- 关键点：`get_empty_cards` 的真实方法号是 **27/5**（生成桥 `_backend_generated.py`），
  不是 gpui 源码里写的 27/2（后者会落到 `write_tts_stream`）；`api_index` 的 Python
  解析器改为允许 raw 方法带 docstring；`create_backup` 的返回是 `generic.Bool`，
  默认 `false`（表示“当前不需要备份”），不是错误。
- 完成标准：`maintenance` 门绿 + 全量 CTest 全绿。
- 实测（2026-12-01）：`maintenance` 的线格式 + 真 dll 槽通过（新建集合检查库/空卡片、
  未使用媒体入回收站再还原、备份目录出现 colpkg）；全量 CTest **27/27**；`cargo check` 通过。

#### B48 · 标签树与标签维护（2026-12-01）
- 状态：✅ 已完成并验证（2026-12-01）
- 设计：延续「维护」菜单，补齐 gpui 的标签侧：
  ① 清理未使用标签（`clear_unused_tags` 45/0，返回移除数，可撤销）；
  ② 重命名标签前缀（`rename_tags` 45/6，输入当前/新前缀）；
  ③ 移动标签到新父标签（`reparent_tags` 45/5，父标签留空即移到顶层）；
  ④ 查看标签树（`tag_tree` 45/4，递归解码 `TagTreeNode` 并用 QTreeWidget 展示层级/折叠状态）。
- 独占文件：`tests/tst_tags.cpp`
- 共享文件（已登记）：`src/api.h`、`backend/src/api.rs`、`tests/tst_api_index.cpp`
  （45/0、45/3、45/4、45/5、45/6）、`src/sched_codec.{h,cpp}`（`encodeRenameTagsRequest`/
  `encodeReparentTagsRequest`/`decodeTagTree`、`TagTreeNode`）、`src/anki_backend.{h,cpp}`
  （`tagTree`/`clearUnusedTags`/`renameTagPrefix`/`reparentTags`）、`src/browser.{h,cpp}`、
  `tests/tst_window_e2e.cpp`（维护菜单动作断言）、`CMakeLists.txt`（`tags` 门）
- 关键点：标签树是递归 protobuf 子消息；重命名/移动返回 `OpChangesWithCount`，
  界面显示受影响笔记数；清理未使用标签只删注册表中无人引用的标签。
- 完成标准：`tags` 门绿 + `window_e2e` 仍绿 + 全量 CTest 全绿。
- 实测（2026-12-01）：`tags` 的线格式 + 真 dll 槽通过（`beta::child` 重命名为
  `delta::child`、`alpha` 移到 `group` 下、树结构随之为 `group::alpha`，清理无错）；
   全量 CTest **28/28**；`cargo check` 通过。

#### B49 · 牌组管理：重命名/移动/取消埋藏/按牌组导出（2026-12-01）
- 状态：✅ 已完成并验证（2026-12-01）
- 设计：牌组右键菜单补齐 gpui 的牌组侧操作：
  ① 重命名牌组（`rename_deck` 7/18，输入新名，`::` 自动建父级）；
  ② 移动到父牌组（`reparent_decks` 7/17，`new_parent=0` 表示移到顶层）；
  ③ 取消整副牌组埋藏（`unbury_deck` 13/13，`Mode ALL=0` 同时恢复手动与兄弟埋藏）；
  ④ 按牌组导出 apkg（`export_apkg` 39/4，`ExportLimit.deck_id=2` 限定为单牌组）；
  ⑤ 过滤牌组（动态牌组）识别（`get_deck` 7/8，`Deck.oneof kind.filtered=7` 是否出现）
  决定是否显示「重建/清空」动作，`rebuild_filtered_deck` 13/16 / `empty_filtered_deck` 13/15。
- 独占文件：`tests/tst_decks.cpp`
- 共享文件（已登记）：`src/api.h`、`backend/src/api.rs`、`tests/tst_api_index.cpp`
  （7/8、7/17、7/18、13/13、13/15、13/16、39/4）、`src/deck_codec.{h,cpp}`
  （`encodeDeckId`/`encodeRenameDeck`/`encodeReparentDecks`/`decodeDeckIsFiltered`）、
  `src/sched_codec.{h,cpp}`（`encodeUnburyDeckRequest`/`encodeExportDeckRequest`）、
  `src/anki_backend.{h,cpp}`（`renameDeck`/`reparentDecks`/`deckIsFiltered`/`unburyDeck`/
  `rebuildFilteredDeck`/`emptyFilteredDeck`/`exportDeckApkg`）、`src/main.cpp`
  （右键菜单 + 对话框）、`CMakeLists.txt`（`decks` 门）
- 关键点：`reparent_decks` 的 `new_parent` 是 proto3 普通 int64，0 会被消省略；
  rslib 把 0 解读为 `None`（顶层），所以编码处直接省略即可，无需显式写 0。
  过滤牌组判定看 `Deck` 的子消息字段 7 是否存在，不能用名字前缀猜测。
  `export_apkg` 返回 `uint32` 已导出笔记数，导出前必须先关闭/切走写事务。
- 完成标准：`decks` 门绿 + 全量 CTest 全绿。
- 实测（2026-12-01）：`decks` 的线格式 + 真 dll 槽通过（重命名后旧名消失、子牌组
  `B49 Renamed::B49 Child` 出现再移回顶层、埋藏后新卡数 1→0、`unbury_deck` 恢复为 1、
  单牌组导出 apkg 非空）；全量 CTest **30/30**。

#### B50 · 标签查找替换（2026-12-01）
- 状态：✅ 已完成并验证（2026-12-01）
- 设计：浏览器「维护」菜单新增「查找替换标签…」对话框（`TagFindReplaceDialog`），
  经 `find_and_replace_tag` 45/9 对选中笔记（或全部笔记）做标签子串替换：
  支持字面量 / 正则、区分大小写开关；替换串为空即删除匹配标签。
- 独占文件：`tests/tst_replacetags.cpp`
- 共享文件（已登记）：`src/api.h`、`backend/src/api.rs`、`tests/tst_api_index.cpp`
  （45/9）、`src/sched_codec.{h,cpp}`（`encodeFindAndReplaceTagRequest`）、
  `src/anki_backend.{h,cpp}`（`findAndReplaceTags`）、`src/browser.{h,cpp}`
  （`TagFindReplaceDialog` + 菜单项）、`CMakeLists.txt`（`replacetags` 门）
- 关键点：空替换串必须用 `appendBytes` 写入（`appendString` 会省略空串，
  导致后端读成“未设置”而不是“删除”）；`note_ids` 为空表示全部笔记；
  替换串含空格时 rslib 返回错误（标签分隔符非法），界面需提示且不改动集合。
  返回的 count 是“受影响笔记数”，不是标签数。
- 完成标准：`replacetags` 门绿 + 全量 CTest 全绿。
- 实测（2026-12-01）：`replacetags` 的线格式（含空替换字段仍在）通过；真 dll 槽覆盖
  字面量替换、大小写敏感未命中/不敏感命中、正则替换、删除标签、含空格替换被拒且
  状态不变、空 `note_ids` 作用于全库；全量 CTest **30/30**。

#### B51 · 浏览器卡片批量操作（2026-12-01）
- 状态：✅ 已完成并验证（2026-12-01）
- 设计：浏览器「批量操作」菜单补齐 gpui 的卡片级动作（均作用于多选卡片）：
  ① 设置旗帜（`cards.set_flag` 5/4，一次请求设 0–7，0 为清除）；
  ② 移动到牌组（`cards.set_deck` 5/3，弹牌组下拉，返回受影响卡片数）；
  ③ 重新定位新卡（`scheduler.sort_cards` 13/21，起始位置/步长/随机/顺移，默认值取自
  `scheduler.reposition_defaults` 13/29）；
  ④ 立即评分（`scheduler.grade_now` 13/20，Again/Hard/Good/Easy 四项子菜单）；
  ⑤ 设置到期（复用 13/19）与忘记/重排为新卡（复用 13/17、13/18）。
- 独占文件：`tests/tst_browserops.cpp`
- 共享文件（已登记）：`src/api.h`、`backend/src/api.rs`、`tests/tst_api_index.cpp`
  （5/3、13/20、13/21、13/29、13/17）、`src/sched_codec.{h,cpp}`
  （`encodeSetDeckRequest`/`encodeSetFlagList`/`encodeGradeNowRequest`/
  `encodeSortCardsRequest`/`decodeRepositionDefaults`、`RepositionDefaults`）、
  `src/anki_backend.{h,cpp}`（`setFlags`/`setCardDeck`/`gradeNow`/`sortCards`/
  `repositionDefaults`）、`src/browser.{h,cpp}`（批量菜单 + 动作）、`CMakeLists.txt`
  （`browserops` 门）
- 关键点：`set_flag` 的 card_ids 是 repeated；单卡门面（`setFlag`）保留给复习器，
  批量走同一 wire 形状新编码器。`sort_cards` 的起始位置是绝对到期位置，新卡 due
  会直接变成该值；`grade_now` 返回 `OpChanges`（不是 WithCount），所以门面返回 bool。
  `reposition_defaults` 是空请求，回 `{random=1,shift=2}` 两个 bool。
- 完成标准：`browserops` 门绿 + `api_index` 仍绿 + 全量 CTest 全绿。
- 实测（2026-12-01）：`browserops` 线格式（含 flag=0 省略、sort 的起始/步长/随机）
  与真 dll 槽通过（旗帜 0→5→0、移牌组后 `cardFull.deckId` 跟上、重定位后 due=1000、
  `grade_now` 后不再为新卡、设置到期、忘记后 queue 回到 0）；`api_index` 绿。

#### B52 · 更改笔记类型（2026-12-01）
- 状态：✅ 已完成并验证（2026-12-01）
- 设计：浏览器「批量操作」新增「更改笔记类型…」：先取 `notetypes.get_change_info`
  23/14 得到旧字段名、新笔记类型的字段/模板名及当前字段→新字段映射，弹窗里每个旧字段
  一个下拉选目标字段（或「空白」），每个旧模板一个下拉选新模板（或「删除」），确认后
  调 `notetypes.change` 23/15 批量转换选中笔记。
- 独占文件：`tests/tst_changenote.cpp`
- 共享文件（已登记）：`src/api.h`、`backend/src/api.rs`、`tests/tst_api_index.cpp`
  （23/14、23/15）、`src/sched_codec.{h,cpp}`
  （`encodeGetChangeNotetypeInfo`/`decodeChangeNotetypeInfo`/`encodeChangeNotetype`、
  `ChangeNotetypeInfo`、`appendInt32Always`/`readInt32Array`）、
  `src/anki_backend.{h,cpp}`（`changeNotetypeInfo`/`changeNotetype`）、
  `src/browser.{h,cpp}`（对话框 + 菜单项）、`CMakeLists.txt`（`changenote` 门）
- 关键点：映射数组 `new_fields`/`new_templates` 里 **0 与 -1 都有语义**（0 = 第 0 个
  目标，-1 = 空白/删除），而 protobuf 会省略 0，所以必须用 `appendInt32Always` 逐项
  写成 varint；解码侧 `readInt32Array` 同时吃 packed（wire 2）与 unpacked（wire 0），
  保留 -1。新笔记类型必须与旧的不同，否则界面直接拒绝。
- 完成标准：`changenote` 门绿 + `api_index`/`browserops` 仍绿 + 全量 CTest 全绿。
- 实测（2026-12-01）：`changenote` 线格式（0 与 -1 原样保留、packed/unpacked 两形）
  与真 dll 槽通过（Basic→另一笔记类型后字段值按映射落位、模板映射生效）；
  `changenote|api_index|browserops` 三绿。

#### B53 · JSON 笔记导入 + 缺失媒体笔记定位/标记（2026-12-01）
- 状态：✅ 已完成并验证（2026-12-01）
- 设计：① 「导入/导出 CSV」菜单新增「导入 JSON…」，把 `{"notes":[…]}`（`ForeignData`/
  `ForeignNote` 形状：`fields`/`tags`/`notetype`/`deck`）交给 `import_export.import_json_file`
  39/9，回 `ImportResponse`（新增/更新/重复/冲突计数）；② 媒体检查发现缺失文件后，
  对 `missing_media_notes` 提供「浏览笔记」（搜 `nid:…`）与「添加标签」（加
  「缺失媒体文件」标签）两项动作。
- 独占文件：`tests/tst_mediajson.cpp`
- 共享文件（已登记）：`src/api.h`、`backend/src/api.rs`、`tests/tst_api_index.cpp`
  （39/9）、`src/sched_codec.{h,cpp}`（`encodeImportJsonFile`、`decodeCheckMedia` 的
  packed 分支）、`src/anki_backend.{h,cpp}`（`importJsonFile`）、`src/browser.{h,cpp}`
  （`importJsonFile`/`browseMissingMedia`/`tagMissingMedia` + 菜单项 + 检查媒体提示）、
  `CMakeLists.txt`（`mediajson` 门）
- 关键点：`import_json_file` 的路径是 `generic.String{val=1}`；`CheckMediaResponse` 的
  `missing_media_notes` 是 repeated int64，prost 默认 **packed**（wire 2），原解码只认
  unpacked（wire 0），会静默丢空——这是本轮抓到的真 bug，现两种都吃。导入不存在的
  文件必须回错误，不能静默 0 条。
- 完成标准：`mediajson` 门绿 + `api_index` 仍绿 + 全量 CTest 全绿。
- 实测（2026-12-01）：`mediajson` 线格式（字段 1 路径、field 3 packed 两 id）通过；
  真 dll：缺媒体笔记 id 被 `check_media` 报出、加标签后回读到「缺失媒体文件」标签、
  JSON 导入 newNotes=1 且可按 `tag:importedjson` 搜到、缺文件导入报错；全量 CTest **33/33**。

#### B54 · 模板与笔记类型管理（2026-12-01）
- 状态：✅ 已完成并验证（2026-12-01）
- 设计：牌组详情新增「笔记类型…」入口，打开 `NotetypeManagerDialog`：左侧列出全部笔记类型
  （`get_notetype_names_and_counts`，带笔记数），右侧编辑名称、排序字段、字段表（可改名/增删/上下移）、
  模板表与正/背模板/RTL 等配置，另有样式 CSS、新建基础/填空类型、删除（按使用数二次确认）、
  恢复标准模板。读取用 `get_notetype`（23/6），写回整份 `Notetype` 走 `update_notetype`（23/1，
  可撤销）；新建 stock 类型用 `get_stock_notetype_legacy`（23/5）→ JSON 原样 → `add_notetype_legacy`（23/2）。
  未知的 `other` 字段逐字节保留，避免读写往返丢配置。
- 独占文件：`src/notetypes.{h,cpp}`（新）、`tests/tst_notetype.cpp`（新门）
- 共享文件（已登记）：`src/api.h`、`backend/src/api.rs`、`tests/tst_api_index.cpp`
  （23/0,1,2,5,6,8,9,11,14,15,17）、`src/sched_codec.{h,cpp}`（字段/模板/配置编解码 +
  `decodeNotetypeUseCounts`/`encodeNotetypeId`/`encodeStockNotetype`/`encodeJson`/
  `encodeRestoreNotetypeToStock`）、`src/anki_backend.{h,cpp}`（`notetypeUseCounts`/`notetype`/
  `addNotetype`/`updateNotetype`/`removeNotetype`/`addStockNotetype`/`restoreNotetypeToStock`）、
  `src/main.cpp`（入口按钮）、`CMakeLists.txt`、`justfile`（`check-notetype`）
- 关键点：`OpChangesWithId` 的 `id` 在 `add_notetype`/`add_notetype_legacy` 成功后必定存在；
  该解码器复用 `deck_codec.cpp` 的既有实现，不再重复定义（否则 anki_core 会 LNK2005）。
  stock JSON 的 id 为 0，`add_notetype_legacy` 会分配新 id；同名类型由 rslib 自动追加 `+`。
- 完成标准：`notetype` 门绿 + 全量 CTest 全绿。
- 实测（2026-12-01）：`notetype` 4 条用例通过（完整 Notetype 线往返含 `other`/`other` 空、
  空 id 省略、`NotetypeId`/`StockNotetype`/`generic.Json`/`OpChangesWithId` 线格式；真 dll 改名
  与改字段后写回读回、新建 stock 类型并删除后列表恢复原数量）；全量 CTest **34/34**。

#### B55 · 输入答案 / 挖空点按揭示 / Ctrl+0–7 旗帜（2026-12-03）
- 状态：✅ 已完成并验证（2026-12-03）
- 设计：对齐 gpui 的复习输入交互。rslib 在正/背模板里留下 `[[type:Field]]`、
  `[[type:cloze:Field]]`、`[[type:nc:Field]]` 标记，壳层解析后：
  问题面把标记换成 `<input id=typeans>`（沿用笔记者字段字体）；提交时读输入的文本，
  调 `compare_answer`（27/15）得到 `<code id=typeans>` diff，再把背面的标记换成它
  （含 aqt 的 `<hr id=answer>` 位置规则）；`cloze:` 的期望值先经
  `extract_cloze_for_typing`（27/16）按当前模板 ord 收窄。字段为空时按 aqt 移除占位。
  输入框 focus 时关闭 `CardHost` 的加速键桥，数字/空格/r 正常打进文本框；Enter 在页内
  提交（桥关闭时 WebView2 不再替壳层吃掉按键）。另有 `.cloze[data-cloze]` 点按揭示，
  以及 AcceleratorKeyPressed 桥认领 Ctrl+0–7 设置/清除旗帜（0 清除）。
- 独占文件：`src/typeanswer.{h,cpp}`（新）、`tests/tst_typeanswer.cpp`（新门）
- 共享文件（已登记）：`src/api.h` + `backend/src/api.rs`（27/15、27/16）、
  `tests/tst_api_index.cpp`（两条对账）、`src/sched_codec.{h,cpp}`（两个请求编码）、
  `src/anki_backend.{h,cpp}`（`compareAnswer`/`extractClozeForTyping`）、
  `src/card_host.{h,cpp}`（`setStudyShortcutsEnabled` + `flagShortcutPressed` + Ctrl+数字）、
  `src/reviewer.{h,cpp}`（状态/渲染/消息/快捷键门控/两条页面脚本）、
  `src/reviewshortcut.cpp`（消息形状修复）、`tests/tst_reviewshortcut.cpp`、
  `tests/tst_window_e2e.cpp`、`CMakeLists.txt`、`justfile`（`check-typeanswer`）
- 关键点：`provided` 为空是合法输入（用户什么都没打），线编码必须显式写 field 2，
  不能按 proto3 空字符串省略；`postMessage(JSON.stringify(obj))` 到宿主的
  `get_WebMessageAsJson` 是带引号的 JSON 字符串，宿主对象解码器会拒收——直接 post 对象。
  Enter 在输入法组词（`isComposing` / 229）时属于确认候选，不能提交答案；Escape 先让输入框
  失焦把快捷键交回壳层，再按一次才退出复习；聚焦期间自动前进暂停，避免打字时卡片翻面。
- 完成标准：`typeanswer` / `reviewshortcut` / `api_index` / `window_e2e` 绿 + 全量重链通过。
- 实测（2026-12-03）：`typeanswer` 7/7（标记解析、正/背替换、`hr id=answer` 规则、消息契约、
  输入法/Escape 脚本守卫、小键盘旗帜映射、空 expected 线格式；真 dll 的 `compare_answer` diff、
  挖空提取）；`window_e2e` 三条新槽（输入 Back → Enter → `.typeGood`，Ctrl+5 写回 flags=5、
  Ctrl+0 清零；挖空 `[...]` 点按显示文本；仅含 c2 的填空卡按 `ord+1` 取期望值后输入成功）；
  `api_index` 通过。

#### B67 · 图像遮挡对齐/成组/拆组（2026-12-03）
- 状态：✅ 已完成并验证（2026-12-03）
- 设计：对齐目标与 Anki 一致——多选按选区包围盒，单选按整张画布；六种模式写回 rect，
  已对齐的形状不产生撤销记录。成组把所有所选 `ordinal` 归一到最小值（最小提示：`cN` 是卡序，
  同一 `cN` 的多形状在正面一起被遮挡），拆组从共用序号里保留第一个、其余依次取 `max+1`。
- 撤销语义修正：`undo`/`redo` 之前直接清空选区，导致「撤销后按钮操作无效」；现在按形状数量
  过滤保留仍有效的索引。
- 独占文件：`src/imageocclusion.{h,cpp}`、`tests/tst_imageocclusion.cpp`
- 实测（2026-12-03）：`imageocclusion` 15/15；截图 `out/snap/imageocclusion-align.png`
  已核对（对齐后两形状重合、组框与手柄、工具栏新增对齐/成组/拆组）。

#### B66 · 图像遮挡画布缩放/平移（2026-12-03）
- 状态：✅ 已完成并验证（2026-12-03）
- 设计：`imageRect()` 在适配矩形上叠 `m_zoom`（0.5–5.0）与 `m_pan`；`toImage`/`toWidget`
  同源，绘制、框选、手柄命中共用一套变换。Ctrl+滚轮以指针为锚点缩放（先取锚点图像坐标，
  缩放后回推 pan），普通滚轮平移，中键/空格+左键拖动画布，`复位视图` 恢复 100%。
  视图变化不进撤销栈（不改形状数据）。
- 独占文件：`src/imageocclusion.{h,cpp}`、`tests/tst_imageocclusion.cpp`
- 实测（2026-12-03）：`imageocclusion` 14/14；全量 `just verify` 39/39 + layout 通过。

#### B65 · 图像遮挡画布多选/缩放/撤销（2026-12-03）
- 状态：✅ 已完成并验证（2026-12-03）
- 设计：对齐 gpui I/O 编辑器的选择模型（gpui 还有旋转/多边形/文字/填色，本批不做）。
  选区为索引列表：单击选中、Shift/Ctrl 加选或取消、空白拖框按矩形相交圈选、拖动整体移动；
  选区显示八向手柄，单选直接写该形状 rect，多选按包围盒映射所有形状（最小 4px）。
- 历史：每次结构修改前压入整份形状快照（上限 100），Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z；
  拖动与缩放在松手时用按下前的几何回填快照，空点击不会污染历史。
- 键盘与按钮：Ctrl+A 全选、Ctrl+D 复制（同序号形状保留为一组、分配新 `cN`、偏移 10px）、
  Delete/Backspace 删除、方向键 1px（Shift 10px）、Esc 清空选择；工具栏「全选」「复制」。
- 独占文件：`src/imageocclusion.{h,cpp}`、`tests/tst_imageocclusion.cpp`
- 实测（2026-12-03）：`imageocclusion` 13/13；离屏截图 `out/snap/imageocclusion-handles.png`
  已核对（两处遮挡 + 组包围盒 + 八向手柄 + 新工具栏）。

#### B64 · 图像遮挡编辑（2026-12-03）
- 状态：✅ 已完成并验证（2026-12-03）
- 设计：对齐 gpui 编辑器里的 I/O 编辑。`GetImageOcclusionNoteResponse` 的 oneof 两种结果都处理：
  `note`(1) 与 `error`(2)；`note.image_data`、`occlusions`(每组 `shapes`+`ordinal`)、`header`、
  `back_extra`、`tags`、`image_file_name`、`occlude_inactive` 全部解码。形状的属性表
  （`name`/`value`，值里 `\:`、`\\` 反转义）按 `rect`（left/top/width/height）与
  `ellipse`（中心 left/top + rx/ry）还原成画布坐标；回包组序来自后端哈希表，解码后按
  `ordinal` 稳定排序，保证 UI 与测试确定性。
- 交互：对话框新增编辑模式（`loadNote`），载入图片/形状/字段，标题改为「编辑图像遮挡」，
  保存按钮改「保存修改」并存 37/5；换图按钮禁用并关闭拖放（37/5 无 image 字段，换了也不会保存）。
  入口：浏览器「批量操作 → 编辑图像遮挡…」，多条选中时提示单条，非 I/O 笔记弹后端错误。
- 独占文件：`src/imageocclusion.{h,cpp}`、`tests/tst_imageocclusion.cpp`、`src/browser.{h,cpp}`
- 共享文件（已登记）：`src/api.h` + `backend/src/api.rs`（37/1、37/5）、`tests/tst_api_index.cpp`、
  `src/anki_backend.{h,cpp}`
- 实测（2026-12-03）：`imageocclusion` 12/12；`api_index` 通过；全量 `just verify` 39/39 + layout 通过；
  离屏截图 `out/snap/imageocclusion-edit.png` 已核对（两处遮挡、选择态高亮、换图按钮禁用）。

#### B63 · 图像遮挡创建（2026-12-03）
- 状态：✅ 已完成并验证（2026-12-03）
- 设计：对齐 gpui 的 Image Occlusion 基础创建。对话框支持文件选择与拖入图片，图片按比例
  适配画布；矩形/椭圆工具拖拽生成遮挡，选择工具可移动，Delete 删除，序号按 `c1…cN` 递增。
  遮挡字段编码与 rslib `cloze.rs` 一致：`{{cN::image-occlusion:rect:left=…:top=…:width=…}}`
  （椭圆存中心点与 rx/ry）。保存调用 `ImageOcclusionService.AddImageOcclusionNote`(37/4)，
  `notetype_id=0` 让 Anki 自动创建/复用标准图像遮挡类型；图片由后端导入媒体库。
- 入口：牌组详情「图像遮挡」按钮；保存前先 `set_current_deck`，笔记落在当前牌组。
- 独占文件：`src/imageocclusion.{h,cpp}`（新）、`tests/tst_imageocclusion.cpp`（新门）
- 共享文件（已登记）：`src/api.h` + `backend/src/api.rs`（37/4）、`tests/tst_api_index.cpp`、
  `src/anki_backend.{h,cpp}`、`src/main.cpp`、`CMakeLists.txt`、`justfile`
  （`check-imageocclusion`）
- 视觉：深色画布 + 半透明红色遮挡与序号，选中为琥珀虚线；离屏截图
  `out/snap/imageocclusion-dialog.png` 已人工核对。
- 实测（2026-12-03）：`imageocclusion` 4/4；`api_index` 通过；全量 `just verify` 通过。

#### B62 · 单牌组上限覆盖（2026-12-03）
- 状态：✅ 已完成并验证（2026-12-03）
- 设计：对齐 Anki 桌面版选项页的「本牌组覆盖」。`CurrentDeck.Limits` 的 review(1)、new(2)、
  desired_retention(7) 是 proto3 optional：显示为三行输入框，留空表示继承预设，显式 0 表示
  当天不再出卡/禁止保留率覆盖。保存时 `encodeConfigLimits` 只重写这三项，
  `review_today`(3)/`new_today`(4)/`review_today_active`(5)/`new_today_active`(6) 与未知字段
  原样保留，再作为 `UpdateDeckConfigsRequest.limits`(6) 发送。
- 校验：上限 0–100000 的非负整数，保留率 0.70–0.97；非法输入弹窗且不提交。
- 独占文件：`src/deckoptions.*`（Limits 解析/编码、对话框覆盖行、保存校验）、
  `tests/tst_fsrssim.cpp`（门）
- 实测（2026-12-03）：`fsrssim` 15/15；全量 `just verify` 通过。

#### B61 · 预设管理 + 更新请求字段修正（2026-12-03）
- 状态：✅ 已完成并验证（2026-12-03）
- 设计：对齐 gpui 选项页的「复制 / 重命名 / 删除预设」。复制把当前 DeckConfig 的 id 归零并
  改名，交给 `update_deck_configs` 创建并应用到当前牌组；重命名保留 id；删除发送
  `configs=[默认预设]` + `removed_config_ids=[当前 id]`，引用该预设的牌组自动回落默认预设。
  默认预设（id=1）禁止删除。
- 字段修正：`UpdateDeckConfigsRequest` 的 `card_state_customizer` 是字段 **5**（此前写成 6，
  会覆盖 `limits` 消息）；`CurrentDeck.Limits` 现在原样回写到字段 6；`fsrs_health_check`
  回写字段 11。三处一起保证保存选项不再丢单牌组上限/自定义脚本/健康检查开关。
- 独占文件：`src/deckoptions.*`（预设行与槽）、`tests/tst_fsrssim.cpp`（门）
- 共享文件（已登记）：`src/anki_backend.{h,cpp}`（`duplicateDeckConfig` /
  `renameDeckConfig` / `removeDeckConfig`）、`src/deckoptions.h`（`DeckConfigUpdateRequest`、
  `encodeDeckConfigIdentity`）
- 实测（2026-12-03）：`fsrssim` 13/13；全量 `just verify` 通过。

#### B60 · 牌组选项 FSRS 区块（2026-12-03）
- 状态：✅ 已完成并验证（2026-12-03）
- 设计：对齐 Anki 桌面版选项页的 FSRS 部分。启用开关、目标保留率（0.70–0.97，步进 0.01）、
  最大间隔（1–36500 天）、七天简单日芯片（100% / 50% / 0% 循环）、新卡不受复习上限限制。
  保存时只改写 Config 字段 4 / 16 / 37，其余字段（含已训练权重与未知字节）原样保留；
  集合级开关由新的 `updateDeckConfigs(switches)` 重载显式发送，两参数重载仍自动保留。
- 独占文件：`src/deckoptions.*`、`tests/tst_fsrssim.cpp`（门）
- 共享文件（已登记）：`src/anki_backend.{h,cpp}`（显式开关重载）、`src/deckoptions.h`
  （`DeckConfigSwitches`、`encodeConfigWithFsrsEdits`）
- 视觉：沿用原生表单；简单日芯片按状态着色（100% 常规 / 50% 琥珀 / 0% 虚线灰）。离屏截图
  `out/snap/deckoptions-fsrs.png`。
- 实测（2026-12-03）：`fsrssim` 11/11；全量 `just verify` 通过。

#### B59 · 新建筛选牌组（2026-12-03）
- 状态：✅ 已完成并验证（2026-12-03）
- 设计：对齐 gpui 牌组选择器的筛选表单。`decks` 19 `get_or_create_filtered_deck(did=0)` 返回
  未保存模板，20 `add_or_update_filtered_deck` 落库；只改写 `Deck.Filtered.reschedule`(1) 与
  `search_terms`(2)，模板中的 preview delays/delay 等字段逐字节保留。搜索语法与浏览器一致。
- 独占文件：`src/filtereddeck.{h,cpp}`（新）、`tests/tst_filtereddeck.cpp`（新门）
- 共享文件（已登记）：`src/api.h` + `backend/src/api.rs`（decks 19/20）、
  `src/deck_codec.{h,cpp}`（模板解码 + 请求编码）、`src/proto_wire.{h,cpp}`
  （`copyFieldsExcept` 从 deckoptions 提升为公共工具）、`src/anki_backend.{h,cpp}`、
  `src/main.cpp`（按钮 + 右键入口）、`CMakeLists.txt`、`justfile`（`check-filtereddeck`）
- 视觉：对话框自绘 QSS，两段条件卡片 + 复选框 + 右对齐按钮；离屏截图
  `out/snap/filtereddeck-dialog.png` 已人工核对。
- 实测（2026-12-03）：`filtereddeck` 4/4；全量 `just verify` 通过。

#### B58 · FSRS 参数优化器 + 集合级开关回写（2026-12-03）
- 状态：✅ 已完成并验证（2026-12-03）
- 设计：对齐 gpui `get_fsrs_params`。`DeckOptionsDialog` 的「优化 FSRS 参数」用当前预设的
  搜索（或 `param_search` 覆盖）、忽略日期、重学步数训练 FSRS-6 权重；成功后只替换 Config
  字段 6（packed float），其余字段与未知字节原样保留，再写回同一预设。健康检查由集合开关
  `fsrs_health_check` 控制，结果在完成后提示。
- 附带修复：`UpdateDeckConfigsRequest` 的 `card_state_customizer`、`new_cards_ignore_review_limit`(7)、
  `fsrs`(8)、`apply_all_parent_limits`(9) 无 proto 存在性，
  之前未发送导致保存即写成 false（关闭 FSRS、清空自定义脚本）。`updateDeckConfigs` 现在先
  读取当前值并原样回写，所有调用方（选项对话框、FSRS Helper）同时受益。（B61 又修正为
  customizer=5 并补回 limits=6。）
- 独占文件：`src/fsrssim.*` 继续承载测试门；新增逻辑在 `src/deckoptions.*`
- 共享文件（已登记）：`src/api.h` + `backend/src/api.rs`（13/30）、`src/sched_codec.*`、
  `src/anki_backend.*`
- 实测（2026-12-03）：`fsrssim` 9/9；全量 `just verify` 通过。

#### B57 · FSRS 学习量模拟器（2026-12-03）
- 状态：✅ 已完成并验证（2026-12-03）
- 设计：对齐 gpui `run_fsrs_simulator`。两页共用同一请求：参数、每日新卡/复习上限、最大间隔、
  简单日、复习排序、封禁阈值全部取自当前预设；「每日复习模拟」输出逐日复习/新卡/耗时并聚合为
  12 段柱状图，「目标保留率工作量」比较 70–97% 各档的复习量、耗时与期末记忆量，可切换四种
  曲线指标。预设未保存 FSRS 参数时使用 `defaults` 里的 FSRS-6 权重并提示，不写回集合。
- 独占文件：`src/fsrssim.{h,cpp}`（新）、`tests/tst_fsrssim.cpp`（新门）
- 共享文件（已登记）：`src/api.h` + `backend/src/api.rs`（13/33、13/34）、
  `src/sched_codec.{h,cpp}`（请求编码 + 两个响应解码）、
  `src/deckoptions.{h,cpp}`（Config FSRS 字段 + `defaults` 解析）、
  `src/anki_backend.{h,cpp}`（`simulateFsrsReview` / `simulateFsrsWorkload`）、
  `src/main.cpp`（右键入口）、`src/deckoptions.cpp`（选项对话框按钮）、`CMakeLists.txt`、
  `justfile`（`check-fsrssim`）
- 视觉：对话框自绘 QSS（深/浅色同源），汇总卡片 + 圆角渐变柱状条；两页离屏截图核对
  （`out/snap/fsrssim-review.png`、`out/snap/fsrssim-workload.png`）。
- 实测（2026-12-03）：`fsrssim` 7/7——请求线格式（packed 浮点、optional 0 阈值、preset 搜索）、
  两个响应解码、真 dll 30 天复习与工作量模拟、两页渲染与结果文案；全量 `just verify` 通过。

#### B56 · 自定义学习（六种模式，2026-12-03）
- 状态：✅ 已完成并验证（2026-12-03）
- 设计：对齐 gpui `run_custom_study` 并扩展。对话框左侧六个模式，右侧随模式切换：
  增加今日新卡 / 增加今日复习（只延长当前牌组今日上限，展示可增加与已增加数量）；
  复习最近遗忘 / 提前复习 / 预览新卡 / 按标签突击（创建或复用「自定义学习进程」筛选牌组）。
  按标签突击可限定到期 / 新卡 / 复习 / 全部，并填写包含 / 排除标签（空格分隔）。
  创建成功后主窗口刷新牌组列表并直接进入该筛选牌组；在筛选牌组上入口会提示不可用。
- 独占文件：`src/customstudy.{h,cpp}`（新）、`tests/tst_customstudy.cpp`（新门）
- 共享文件（已登记）：`src/api.h` + `backend/src/api.rs`（13/27、13/28）、
  `src/sched_codec.{h,cpp}`（request 编码 + defaults 解码）、
  `src/anki_backend.{h,cpp}`（`customStudy` / `customStudyDefaults`）、
  `src/main.cpp`（按钮/右键入口 + 创建后进入筛选牌组）、`CMakeLists.txt`、
  `justfile`（`check-customstudy`）
- 视觉：面板/导航/QSpinBox 箭头都有独立 QSS；深色截图核对（`out/snaps/customstudy-dialog*.png`）。
  注意成员函数 `QWidget::styleSheet()` 会遮蔽同名自由函数，样式构造函数需换名调用。
- 实测（2026-12-03）：`customstudy` 4/4——六种请求线格式（含 cram 子消息与重复标签）、
  defaults 解码、真 dll 上额度追加（`extendNew == 5`）与 cram 建出「自定义学习进程」筛选牌组、
  六页离屏渲染与额度提交；全量 `just verify` 通过。

#### B42 · 复习器 Shift+A 自动前进（2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，从 anki-gpui 回迁）
- 设计：按当前牌组预设的 `seconds_to_show_question` / `seconds_to_show_answer` 与
  `question_action` / `answer_action` 自动翻面或评分；默认关闭，`Shift+A` 仅在本轮复习生效。
  动作映射：0 埋卡、1 Again、2 Good、3 Hard、4 提醒（保留当前卡），问题面 1 = 提醒。
- 独占文件：无
- 共享文件（已登记）：`src/deckoptions.{h,cpp}`（四个字段解码 + 动作枚举）、
  `src/reviewer.{h,cpp}`（定时器 + 切换 + 超时动作 + 分发）、`src/reviewshortcut.cpp`
  （`'A'` 与白名单）、`tests/tst_reviewshortcut.cpp`、`tests/tst_window_e2e.cpp`
- 完成标准：`reviewshortcut` 与 `window_e2e` 门绿 + 全量重链通过。
- 实测（2026-11-30）：`window_e2e` 全槽通过；全量 CTest 24/24。

#### B41 · 复习器 E 编辑当前笔记（2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，从 anki-gpui 回迁）
- 设计：`E` / 「更多 › 编辑笔记…」→ `editNoteRequested(noteId)` → `EditNoteDialog`；
  字段 HTML 转纯文本编辑，保存经 `update_notes`（保留撤销）。
- 独占文件：无
- 共享文件（已登记）：`src/editor.{h,cpp}`（`EditNoteDialog`）、`src/reviewer.{h,cpp}`（信号 + 菜单 + 分发）、
  `src/main.cpp`（信号 → 对话框）、`src/reviewshortcut.cpp`（`E` 与白名单）、
  `tests/tst_reviewshortcut.cpp`、`tests/tst_window_e2e.cpp`
- 完成标准：`reviewshortcut` 与 `window_e2e` 门绿 + 全量重链通过。
- 实测（2026-11-30）：`window_e2e` 全槽通过；全量 CTest 24/24。

#### B40 · 复习器 Ctrl+Alt+I 上一张卡信息（2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，从 anki-gpui 回迁）
- 设计：评分成功时记录本轮最后一张已答卡；`Ctrl+Alt+I` / 菜单用它打开 `CardInfoDialog`。
- 独占文件：无
- 共享文件（已登记）：`src/reviewer.{h,cpp}`（记录 + 动作 + 菜单 + 分发）、
  `src/reviewshortcut.cpp`（Ctrl+Alt+I 与白名单）、`tests/tst_reviewshortcut.cpp`
- 完成标准：`reviewshortcut` 门绿 + 全量重链通过。
- 实测（2026-11-30）：`reviewshortcut` 6/6；全量 CTest 24/24。

#### B39 · 复习器 Ctrl+Delete 删除当前笔记（2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，从 anki-gpui 回迁）
- 设计：当前笔记 → `notes.remove_notes`（25/7），连带卡片；保留撤销记录并刷新队列。
- 独占文件：无
- 共享文件（已登记）：`src/sched_codec.{h,cpp}`（`encodeRemoveNotes`）、`src/api.h`（25/7）、
  `src/anki_backend.{h,cpp}`（`removeNotes`）、`src/reviewer.{h,cpp}`（动作 + 菜单 + 分发）、
  `src/reviewshortcut.cpp`（Ctrl+Delete 与白名单）、`tests/tst_reviewactions.cpp`、
  `tests/tst_reviewshortcut.cpp`
- 完成标准：`reviewactions` 与 `reviewshortcut` 门绿 + 全量重链通过。
- 实测（2026-11-30）：`reviewactions` 10/10；全量 CTest 24/24。

#### B38 · 复习器 Ctrl+Alt+E 复制到新笔记（2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，从 anki-gpui 回迁）
- 设计：当前笔记 → `copyNoteRequested(notetypeId, fields)` → 壳层 `AddNoteDialog::prefill`；
  字段 HTML 转纯文本填入，保存走原 `addNote`。
- 独占文件：无
- 共享文件（已登记）：`src/editor.{h,cpp}`（`prefill`）、`src/reviewer.{h,cpp}`（信号 + 菜单 + 分发）、
  `src/main.cpp`（信号 → 对话框）、`src/reviewshortcut.cpp`（Ctrl+Alt+E 与白名单）、
  `tests/tst_reviewshortcut.cpp`、`tests/tst_window_e2e.cpp`
- 完成标准：`reviewshortcut` 与 `window_e2e` 门绿 + 全量重链通过。
- 实测（2026-11-30）：`window_e2e` 全槽通过（含 2 个新增槽）；全量 CTest 24/24。

#### B37 · 复习器忘记当前卡（重置为新卡）（2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，从 anki-gpui 回迁）
- 设计：`Ctrl+Alt+N` 与「更多 › 忘记这张卡（重置为新卡）」走 scheduler 17/18；
  先取 Defaults 的 restore_position/reset_counts 再写入请求，log=true 保留撤销。
- 独占文件：无
- 共享文件（已登记）：`src/sched_codec.{h,cpp}`（Defaults 解码 + 请求编码）、`src/api.h`（17/18）、
  `src/anki_backend.{h,cpp}`（`scheduleCardsAsNew`）、`src/reviewer.{h,cpp}`（动作 + 菜单 + 分发）、
  `src/reviewshortcut.cpp`（Ctrl+Alt+N 与白名单）、`tests/tst_reviewactions.cpp`、`tests/tst_reviewshortcut.cpp`
- 完成标准：`reviewactions` 与 `reviewshortcut` 门绿 + 全量重链通过。
- 实测（2026-11-30）：`reviewactions` 9/9（新增真 dll 重置→撤销槽）；全量 CTest 24/24。

#### B36 · 复习器 O 打开牌组选项（2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，从 anki-gpui 回迁）
- 设计：`O`/`o` 与「更多 › 牌组选项…」都发 `deckOptionsRequested(deckId)`；壳层打开既有
  `DeckOptionsDialog`，复用牌组页同一份读写逻辑。键位走页面捕获，输入控件内不拦截。
- 独占文件：无
- 共享文件（已登记）：`src/reviewshortcut.cpp`（脚本 + 白名单）、`src/reviewer.{h,cpp}`
  （信号 + 菜单项 + 分发）、`src/main.cpp`（信号 → 对话框）、`tests/tst_reviewshortcut.cpp`、
  `tests/tst_window_e2e.cpp`
- 完成标准：`reviewshortcut` 与 `window_e2e` 门绿 + 全量重链通过。
- 实测（2026-11-30）：`reviewshortcut` 6/6；`window_e2e` 全槽通过（含新增 deck options 槽）。

#### B35 · 复习器音频传输与卡片信息快捷键（2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，从 anki-gpui 回迁）
- 设计：`5` 暂停/继续音轨、`6`/`7` 后退/前进 5 秒、`I` 卡片信息；复用 B33 页面捕获通道
  （输入控件内不拦截），宿主白名单分发到 `AudioPlayer` 与 `showCardInfo`。
- 独占文件：无（延续 B33 的 `reviewshortcut` 模块）
- 共享文件（已登记）：`src/reviewshortcut.cpp`（脚本 + action 白名单）、
  `src/audio_player.{h,cpp}`（`togglePause`/`seekRelative`/`isPaused`）、
  `src/reviewer.cpp`（消息分发）、`tests/tst_reviewshortcut.cpp`、`tests/tst_audio.cpp`
- 完成标准：`reviewshortcut` 与 `audio` 门绿 + 全量重链通过。
- 实测（2026-11-30）：`reviewshortcut` 6/6；`audio` 9/9（含真实 30s WAV 暂停/继续）；全量 CTest 24/24。

#### B34 · 旗帜名称自定义（2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，从 anki-gpui 回迁）
- 设计：旗帜名存集合配置 `flagLabels`（`{"1":…,"7":…}` JSON 对象）；缺失/空白项回退默认
  `红旗/橙旗/绿旗/蓝旗/粉旗/青旗/紫旗`。复习器「更多」菜单 7 个旗帜项按配置显示，
  「重命名旗帜…」对话框保存后即时刷新。
- 独占文件：`src/flaglabels.{h,cpp}`（新）、`tests/tst_flaglabels.cpp`（新门）
- 共享文件（已登记）：`src/reviewer.{h,cpp}`（菜单项 + 刷新）、`CMakeLists.txt` / `justfile`（门）、
  `tests/tst_window_e2e.cpp`（旗帜项断言改用完整默认名）
- 完成标准：`flaglabels` 门绿 + `window_e2e` 仍绿 + 全量重链通过。
- 实测（2026-11-30）：`flaglabels` 5/5；`window_e2e` 通过；全量 CTest 24/24。

#### B33 · 复习器符号快捷键（2026-11-30）
- 状态：✅ 已完成并验证（2026-11-30，从 anki-gpui 回迁）
- 设计：`-` 埋卡 / `=` 埋笔记 / `!` 挂笔记 / `@` 挂卡 / `*` 标记笔记 / `M` 更多菜单。
  卡片在 WebView2，安全键走 accelerator 桥；符号键由页面捕获、只在不编辑文本时拦截，
  回传 `anki-review-shortcut` 消息，宿主白名单分发到既有动作。Shift+1–4 不再被误当评分。
- 独占文件：`src/reviewshortcut.{h,cpp}`（新）、`tests/tst_reviewshortcut.cpp`（新门）
- 共享文件（已登记）：`src/card_host.cpp`（Shift 时不消费数字键）、`src/reviewer.cpp`（脚本注入 + 消息分发）、
  `CMakeLists.txt` / `justfile`（门）
- 完成标准：`reviewshortcut` 门绿 + `window_e2e` 仍绿 + 全量重链通过。
- 实测（2026-11-30）：`reviewshortcut` 7/7；`window_e2e` 通过；全量 CTest 23/23。

#### B20 · LAN sync 传输 + 发现 + 自动配对（C++ 桌面端；2026-11-18）
- 状态：🟢 代码完成·已验证（2026-11-18，ZCode agent。`lansync_transport` 6/6 + `lansync_discovery` 6/6 门绿；B8 协议核心四层只复用不改。目标：桌面产品端点
  = anki-qt，对安卓免码自动配对、免档位自动同步；PyQt6 端不再是产品端点，仅保留参考实现与台架）
- 认领者：ZCode agent
- 认领时间：2026-11-18（UTC+8）
- 独占新文件：`src/lansync_server.{h,cpp}`、`src/lansync_client.{h,cpp}`、`src/lansync_discovery.{h,cpp}`、
  `src/lansync_node.{h,cpp}`、`tools/lansync_probe_main.cpp`、`tests/tst_lansync_transport.cpp`、
  `tests/tst_lansync_discovery.cpp`
- 共享文件：`CMakeLists.txt`/`justfile`（追加）；`src/main.cpp`（「局域网同步」入口，随 B21）
- 设计：/info 加 `autopair`+`pair_ticket`（§4.7 票据在带传输，人工安全码比对改日志记录；
  仅两端都宣告 autopair 时发生，device_id 字典序小的一端单向发起）；服务端每路由
  `Connection: close`（§5.1）；autopair 默认开（用户拍板：单人自家局域网）。

#### B21 · LAN sync apkg 数据面 + 固定调度 + UI（C++ 桌面端；2026-11-18）
- 状态：🟡 进行中（2026-11-18，ZCode agent 认领，与 B17 同人顺次）
- 认领者：ZCode agent
- 认领时间：2026-11-18（UTC+8）
- 独占新文件：`tests/tst_lansync_round.cpp`
- 共享文件：`src/main.cpp`（动作行「局域网同步」按钮 + noteLocalWrite 挂钩）、
  `src/settings.{h,cpp}`（lansync 组偏好）
- 调试战果（四层 bug 叠出，全靠日志+裸 Winsock 对照实验定位）：① Windows 下 QTcpSocket 的
  connect 在外来 std::thread 上必超时（主线程同代码秒通）→ 服务端与客户端全部改裸 Winsock；
  ② Winsock select() 在外来线程偶发 -1/error-0 → 非阻塞 accept+Sleep 轮询替代；③ 每对象
  WSAStartup/WSACleanup 对：第二个节点 start() 里的 stop() 触发 WSACleanup 把第一个节点的
  listen socket 一起作废（先启动的必死、后启动的必活，100% 复现）→ 进程级引用计数 lansync_wsa.h；
  ④ /apkg/import body 必须**总是**落盘（小包走内存路径 → importApkg("") 空路径）。
- 设计：apkg push→pull（复用 B10 exportApkg/importApkg + presets；删除不传播的局限照 §6.1，
  UI 常驻说明，hub 暂不做）；调度固定 60s + 写入 5s 去抖/最小间隔 15s + /round/notify 触发，
  无档位 UI；QSettings `lansync/enabled`(默认 true)/`lansync/autopair`(默认 true)/`lansync/port`(5600)；
  身份存收集目录 `lansync-identity.json`（两实例测试天然异 id）。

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
  侧载 10 个 VC143 CRT dll，实测 32 文件 / 73.3 MB（19:43 那轮 76,836,304 B，15:29 那轮 76,821,456 B，
  差的 14,848 B 全在 `anki-qt.exe`；11:45 那轮读到 73.1 是因为
  当时 `anki-qt.exe` 还是 11:36 的旧链接，B4 改动后长了 27 KB）。产物门 `tools/smoke_main.cpp`（**Qt bin 摘出 PATH**
  后从产物目录里跑）：dll 只从 exe 同目录解析 → 新库开库 → 牌组往返 → `CardHost` 真窗口 + `evalJs`
  回读 DOM 并在 C++ 侧比对（日志只打 ASCII，防控制台编码假证据）→ `PASS`。
  **带 control**：删 `anki_cxx.dll` → exit 2、删 `platforms\qwindows.dll` → exit 0xC0000409，
  两者非 0 才算绿；再断言 `anki-qt.exe` 从产物目录起来 6 秒不退出（一次性 `ANKI_QT_COL_DIR`，按 PID 收尾）。
  2026-11-05 15:2x 补了**第二条新鲜度门**（Rust 侧）：`-SkipCargo` 会复用共享 target-dir 里的旧
  `anki_cxx.dll`，而 C++ 照样重编——`backend/src/api.rs` 13:52 加 B9 方法索引、dll 停在 11:51 时
  **冒烟照旧 PASS**（它不调那颗方法），出包门原来看不见这种「新壳配旧桥」。现在拿
  `backend/src/**`+`Cargo.toml` 的最新 mtime 比 dll，旧了就 throw；实测这条会红（exit 1，还没进 cmake）。
  19:4x 把**第一条（C++ 侧）**从「`src/**` 最新源文件 mtime vs 两颗 exe」换成问构建系统本身：
  `ninja -C <build> -n anki-qt anki-qt-smoke` 必须回 `no work to do`。旧写法**把自己的正确构建判成失败**
  （`src/main.cpp` 不是 smoke exe 的输入，B7 改 `main.cpp` 后门红但树是新的）；新写法的 control 是
  `touch tools/smoke_main.cpp` → smoke target 报 `[1/4] … [4/4] Linking` 而 `anki-qt` 单独问仍 `no work to do`。
  **两道门的教训一样**：门判错的代价比漏判大，因为人会开始绕开门（详见 PACKAGING.md §2）。
  顺带钉一条事实：`buildhash` 是 rslib 带的串，重链桥之后**照旧不变**（19:43 又重链一次仍印 `2ef2f7ca`），
  不能拿来当「桥是本轮的」证据。另：`Invoke-AnkiSmoke` 现在跑完删掉自己写的一次性库目录
  （以前一条链留 3~5 份 ×0.1 MB 在 `%TEMP%`），日志留着当证据——19:45 那轮 5 次起跑后目录数仍为 **0**。
  细节与实测数字：[PACKAGING.md](PACKAGING.md)。
- 未做：安装包（MSI/NSIS）/ 代码签名；`just verify` 那七道 CTest 门（+ `check-layout`）没有并进 package（源码树门与产物门分开）。
  （zip 归档已由下面的 C6 做掉。）

#### C6 · 产物归档 + 装机验证
- 状态：✅ 已完成并验证（2026-11-05，Qoder agent）
- 说明：`just install`（`scripts/install.ps1`，不进 dev shell、不构建，缺 `out/dist/anki-qt` 直接 throw）——
  把 C5 的裸目录压成 `out/zip/anki-qt-<git short>-<dirty>-<时间>.zip`（19:45 那轮
  `anki-qt-5f07756-dirty-20261105-1945.zip`，实测 30,436,999 B = **29.0 MB**，目录 73.3 MB；15:32 那轮 30,432,461 B）+ `<zip>.sha256`；解到 `%TEMP%` 后**逐文件 SHA-256 对账**（32 个全一致、文件数相等）证明归档**完整**，
  再从**解压出来的那份**跑冒烟（PATH 摘掉 Qt bin）证明归档**够用**；装到 `-Target`（默认
  `%LOCALAPPDATA%\Programs\anki-qt`）后重跑冒烟 + GUI 6 秒存活。旧副本 **`Move-Item` 隔离**成同级
  `.quarantine-anki-qt-<ts>`，不 `Remove-Item`。三段起跑逻辑收进 `scripts/smoke-lib.ps1`，
  `package.ps1` / `install.ps1` 共用（改完的 `just package` 已重跑复验全绿）。
  **本轮没往默认真机位置装**（装机要先点头），实跑的是 `-Target` 指到 `%TEMP%` 的同一条码路，
  有/无旧副本两条分支都各跑过一次；`-SkipInstall` 也单独跑过。
- 未做：真·第二台机器实测（现在靠改目录 + 摘 PATH 代替）；安装包 / 签名；开始菜单快捷方式（故意为零侵入）。
  细节：[PACKAGING.md](PACKAGING.md) §7。
