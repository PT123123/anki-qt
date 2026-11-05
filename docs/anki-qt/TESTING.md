# 验证门梯子（C3）

一句话：**五道门各管一段，越往下越接近用户**。`proto_wire` / `api_index` 管协议字节与下标，
`backend` 管真 `anki_cxx.dll` 的往返，`card_host` 管 WebView2 能不能出 DOM，
`window_e2e` 管**外壳真的把这几段接起来了**。另有一道产物门 `anki-qt-smoke`（见 `PACKAGING.md`）。

跑法一律走 `just`（`just verify` = 全跑）：

| 门 | CTest 名 | 离屏? | 证明的东西 |
|---|---|---|---|
| `just check` | `proto_wire` `api_index` | 是 | 手写 protobuf 编解码逐字节等于官方；service/method 下标与 `_backend_generated.py` / `api.rs` 三方一致 |
| `just check-backend` | `backend` | 是 | 真 dll 开新库的协议往返：牌组增删、取卡→渲染→评分→撤销、旗帜/暂停、apkg 导出导入、浏览器列与搜索 |
| `just check-card` | `card_host` | **否** | WebView2 宿主能在真窗口里出 DOM（文本 / `document.title` / 计算样式），异常脚本判红 |
| `just check-e2e` | `window_e2e` | **否** | `ReviewerView` / `BrowserView` 的界面路径：按钮、加速键信号、表格点击、行色、菜单动作真的落到后端并改了卡面 |
| — | `anki-qt-smoke` | **否** | 产物目录自带全部依赖（Qt bin 从 PATH 摘掉仍能跑），见 `PACKAGING.md` §3 |

## `window_e2e` 逐个槽（2026-11-05 实测）

夹具：每个槽自己开一份**全新牌库**（`out/build/window-e2e-collection/<tag>`），牌组里用
`addNote` 写 ASCII 标记字段（`E2EREVEALFRONT` / `E2EREVEALBACK` …），断言只认这些标记，
所以任何一次红都能一眼看出是哪一面卡面没换上。卡面文本一律通过
`CardHost::evalJs("document.getElementById('qa').textContent")` 从**渲染进程**读回。

| 槽 | 驱动方式 | 实测证据 |
|---|---|---|
| `reviewerRevealsAnswerWithSpaceAndExitsWithEscape` | `emit CardHost::acceleratorKeyPressed(0x20)` / `0x1B` | 正面 DOM 有 FRONT 且**无** BACK → 翻面后有 BACK；`(1)…(4)` 四颗评分按钮出现、「显示答案」消失，GOOD 文本 `良好 10分钟 (3)`；`finished()` 收到 1 次 |
| `reviewerEaseButtonAnswersAndCtrlZUndoes` | `QTest::mouseClick` 点「显示答案」和「(3)」，`emit …(0x5A)` 撤销 | 状态行 `新 1 · 学 0 · … · 已答 0` → `新 0 · 学 1 · … · 已答 1` → 撤销后回到 `新 1`；「撤销」按钮由 `undoStatus` 点亮 |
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
4. **媒体文件**：`<base href="http://anki-media.local/">` 有设，但没有真图片/音频被加载的用例。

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

## 加门的规矩

界面新路径要**同时**满足：① 断言读的是后端回读或渲染进程 DOM，不是「调用没崩」；
② 至少一条 control 能红（空牌组、查不到的搜索词都算）；③ 覆盖不到的地方在这张表里写清，
不拿点按钮冒充快捷键。
