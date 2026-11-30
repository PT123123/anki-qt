# LAN Sync — 协议核心、互信表、配对码本与配对会话（C++ 侧）

局域网同步 v2 的**字节层**和**本机状态层**：密钥协商、报文信封、配对二维码票据，已配对设备的
持久化（互信表），配对码的签发 / 一次性消费 / 过期清扫，以及把这几样串起来的配对会话编排
（`/pair/begin` 的出码 → `/pair/commit` 的请求/响应 → 双端入库）。这几层都不碰网络、不碰界面——
字节层只做 SPEC-v2 §4 和 §4.7 规定的那些运算，状态层只做 §4.5 那张表、§4.1 码本的服务端规矩，
会话层只处理 §4.1 钉死的那两个 JSON 形状；传输（§5）另做。

规格权威：`docs/lan-sync/SPEC-v2.md`（在本仓之外，与两端共享）。
互操作向量权威：`docs/lan-sync/vectors.json`，由 `anki-desktop/tools/lansync_vectors.py` 生成，勿手改。

## 三份实现，一个对账点

| 端 | 代码 | 语言 |
|---|---|---|
| 桌面（权威） | `anki-desktop/lan_sync/crypto.py` + `pairqr.py` | Python + cryptography |
| 安卓 | `LanPairQr.kt` 等 | Kotlin |
| cppqt6（本文件） | `src/lansync.cpp` | C++ + Qt + Windows CNG |

三份实现**不共用一行代码**，共用的是同一批固定输入和同一份期望值。向量文件改一次，三端都得跟上；
任何一端单方面改了 AAD 拼法、键序或 base64 字母表，它自己的 `lansync` 门当场红。
这是没有真机、没有对端在线时唯一能证明「两端说的是同一套字节」的手段。

## 代码

| 文件 | 作用 |
|---|---|
| `src/lansync.h` / `src/lansync.cpp` | §4.1 协商、§4.2 信封、§4.6 可复现 seal、§4.7 票据；`NonceCache` |
| `src/lansync_store.h` / `src/lansync_store.cpp` | §4.5 互信表：JSON 侧车读写、按 §4.5 的合并规矩、原子替换 |
| `src/lansync_paircodes.h` / `src/lansync_paircodes.cpp` | §4.1 码本服务端半边：签发 / 一次性消费 / 过期清扫 |
| `src/lansync_pairing.h` / `src/lansync_pairing.cpp` | §4.1 会话编排：`PeerInfo` 编解码、`begin` / `makeCommit` / `handleCommit` / `finishCommit` |
| `tests/tst_lansync.cpp` | offscreen 门禁，逐字节对账 `vectors.json` |
| `tests/tst_lansync_store.cpp` | offscreen 门禁，互信表与码本整表跑在 `QTemporaryDir` 上，一次都不碰真收集目录 |
| `tests/tst_lansync_pairing.cpp` | offscreen 门禁，双端配对走同一份 C++ 的两半 API，只碰 `QTemporaryDir` |

`lansync_store` 落的是**本机私有状态**，所以它不进 `collection.anki21b`：库的 schema、apkg 和同步协议
在本项目里是禁改区，而互信表本来就是「你这台机器认识谁」的私密信息，跟着库走只会在同步时把密钥
材料搬到对端。它和 Card IR 侧车是同一套纪律（`QSaveFile` 原子替换 + 损坏必报错），只是文件更小。

**与 SPEC §7 的偏离（已声明，未悄悄改）**：§7 给桌面写的是 `<profile>/lansync/sync.db`（SQLite，
表 `meta`/`devices`/`device_secrets`/`pair_codes`/`sync_log`/`config`）。这一版落的是 JSON 侧车，
而且互信表（`trust.json`）与码本（`pair_codes.json`）**分成两个文件**：两条写路径各写各的，
不会出现「一边读一边被另一边整表覆盖」的窗口。这张表不参与跨端字节对账（互操作由 `vectors.json` 管），
所以介质换了协议不受影响；但要真换成 SQLite 得连带 `Qt6::Sql` 和出包里多一枚 `qsqlite.dll`，
那是**口径问题**，不在竖切里自己定。
§7 背后的设计意图照抄了：桌面把密钥单独放进 `device_secrets`（`anki-desktop/lan_sync/store.py:35`），
理由写在它的文件头里（`store.py:3`——「任何 `/devices` 响应都不带它」），删设备时 `forget()` 连密钥一起删
（`store.py:188-191`）；这边同样不让密钥出现在设备行里，而是放进顶层 `secrets` 段，
门用 `secretIsNotStoredInADeviceRow` 盯的是**磁盘字节**，不是解析后的结构，
并用 `removePeerTakesTheSecretWithIt` 盯「取消配对真的把配对取消了」。
`secret_hex` 本身仍是明文，与桌面 sqlite 那一列同一个姿态（威胁模型见 SPEC §4.1）：边界是文件系统
的用户隔离，偷走这台机器的磁盘已经算彻底沦陷，在这里再套一层加密只会多出一个「钥匙也在本机」的
假保险。

`anki_lansync` 静态库只链 `Qt6::Core` + `bcrypt`。AES-256-GCM 走 Windows CNG，HMAC / SHA-256 /
HKDF 走 `QMessageAuthenticationCode` / `QCryptographicHash` —— **不引入 OpenSSL，不新增运行时依赖**：
出包链里多一个 dll 就多一次「装到别人机器上起不起来」的赌注。

## 覆盖范围

| SPEC 章节 | 状态 |
|---|---|
| §4.1 配对密钥协商（贡献值定序、kid、安全码、配对码包裹密钥） | 已实现 |
| §4.1 配对码本（出码、TTL、一次性消费、过期清扫） | 已实现服务端半边，见下面「配对码本」一节；**`/pair/begin` 的 127.0.0.1 限制属于传输层，未做** |
| §4.1 配对会话编排（begin / commit 请求响应 / 双端入库） | 已实现，见下面「配对会话」一节；**HTTP 搬运、状态码映射与限流（429）属于 §5，未做** |
| §4.2 信封（路由派生密钥、AAD、±300s 窗口、nonce 去重、两种 base64） | 已实现 |
| §4.6 互操作向量 | 已接入，作为门禁的唯一期望值来源 |
| §4.7 配对二维码票据 | 已实现（编解码 + site-local IPv4 校验） |
| §4.5 信任表（读写规矩、合并、原子替换） | 已实现，见下面「互信表」一节；**介质与 §7 有已声明的偏离** |
| §3 mDNS 宣告与发现 | 未做 |
| §5 HTTP 路由（`/info`、`/pair/*`、`/sync/*`） | 未做 |
| §6.1 apkg 数据面（`X-Anki-Envelope` 头的收发） | 核心已备好（`envelopeUrlSafeHeader`），传输未做 |
| §6.2 中继 hub | 未做 |
| 界面（二维码显示 / 扫描 / 安全码核对浮条） | 未做 |

## 门禁

```
just check-lansync         # ctest -R ^lansync$         （字节层，对账 vectors.json）
just check-lansync-store   # ctest -R lansync_store     （互信表 + 码本，整表跑在 QTemporaryDir 上）
just check-lansync-pairing # ctest -R lansync_pairing   （双端配对会话，只碰 QTemporaryDir）
just verify                # 三道都在里面（现在共 10 道 CTest 门）
```

`ANKI_QT_LANSYNC_VECTORS` 是**编译期**定义的绝对路径（`CMakeLists.txt` 里由 `ANKI_LAN_SYNC_ROOT` 拼），
测试在 `initTestCase` 里打不开它就直接 `QVERIFY2` 失败——门不能因为权威文件缺失而跳过然后报绿。

规模按 QTest 自己的口径说清楚，别把槽数当断言数：**21 个槽 = `initTestCase` + `cleanupTestCase` +
19 条真用例**，其中 **7 条是 `control*`**。`-o rep.xml,junitxml` 回读 `tests=21 failures=0`。

用例分两类：`*MatchesVectors` / `*Rule` 钉期望值，`control*` 钉「这个断言真的会红」。7 条 control
全部在门内跑，每次绿的时候都执行过一遍：

| control | 钉住什么 |
|---|---|
| `controlOrderingIsNotCosmetic` | 把 device_id 定序换成固定角色顺序，算出的共享密钥就变 |
| `controlAadSeparatorParticipates` | 用 `_` 当分隔符加密、再用 `|` 解密必须失败；**另带一条正腿**证明这条通道本来能解，否则「失败」毫无意义 |
| `controlCiphertextCannotMoveBetweenRoutes` | 同一份密文搬到另一条路由解不开（路由派生密钥真的在派生） |
| `controlTamperDetection` | 翻掉密文第 4 个字节里的 1 个 bit → `decrypt_failed` |
| `controlTimestampWindow` | 窗外 301s 判 `stale_ts`、窗内 299s 放行（两腿都要，单边红不算证明） |
| `controlReplayRejectedOnce` | 同一个 `(kid, nonce)` 第二次判 `replay`；换 kid 不受影响；窗口过期后放行 |
| `controlKidMismatch` | 信封里的 kid 与期望不符判 `kid_mismatch`，且在解密之前就判 |

## 门能不能红（2026-11-05 实测）

上面那 7 条证明的是「协议断言之间不是摆设」。还差一条腿：**期望值整体漂移时门会不会红**。
权威向量文件是三方共享的规格，不能为了自证去改它，所以自证走**重编**：拿 ninja 给出的原样编译/链接
命令，只替换 `-DANKI_QT_LANSYNC_VECTORS` 指向的文件，产到 `%TEMP%\lansync-redctrl\`，不落在 `out/build` 里。

| 副本 | 与权威文件的差别 | 结果（QTest 槽计数） |
|---|---|---|
| `vectors_good.json` | 逐字节相同（SHA-256 与源文件相等，先证明我的读写编码不撒谎） | 21 passed / 0 failed |
| `vectors_bad.json` | `6d77a43d` → `6d77a43e`（3 处，kid 末位） | 19 passed / **2 failed** |

红的两条正是消费该值的用例：`kidAndSecurityCodeMatchVectors()`、`sealedEnvelopeMatchesVectors()`。
两轮的 `tst_lansync.cpp` 源码、编译命令、链接命令完全一致，唯一变量是那份 JSON——所以红是期望值造成的，
不是夹具坏了。事后回读 `docs/lan-sync/vectors.json`：
`29E60BE86D064C6BAF1E18BA0C1E0879A5D46192CFEA3F1C5B3A3AB15951D431`，与动手前相等，未被改过。

顺带钉住的取证纪律（都是本轮踩过的）：

- 别用 PowerShell 的循环在字节数组里找模式：2 分钟没跑完、烧掉 152s CPU 后被我按 PID 杀掉。
  文本级 `String.Replace` + `[IO.File]::WriteAllText`（UTF-8 无 BOM）秒出，且能自证往返无损。
- 别把 `Get-Content` + `Set-Content` 用在带中文的文件上（`vectors.json` 里有注释和设备名）。
- `-o rep.xml` 不带 `,junitxml` 时 QTest 落的是**文本**日志（扩展名骗人）。两种都能读数，但要先确认拿到的是哪种。

## 互信表（§4.5，2026-11-05 第二刀）

`src/lansync_store.{h,cpp}` 里的 `TrustStore`：一份 JSON 侧车，记「这台机器认识谁」。
会失败的 API 一律返回**错误码**而不是异常（与 `lansync::openEnvelope` 同风格，界面按码选文案）：
`bad_path / read_failed / corrupt / bad_version / write_failed / rename_failed / not_found / bad_peer_id`。
（`find()` / `pairedDevices()` 是只读查询，没有 `*error` 出参：读坏了就返回 false，界面按空列表处理就行，
错误详情在写路径上才有意义。）

`load()` 把四种情况分开，这是这张表最容易出事的地方：

| 磁盘状态 | 返回 | 出参 |
|---|---|---|
| 文件不存在 | `true` | 空表（真的没配对过） |
| 空文件 / 半截 JSON / 顶层形状不对 / 某一行不是对象 | `false` + `corrupt` | **清空** |
| `v` 缺失、不是 JSON 数字、或不等于 `kSchemaVersion`（高低都算） | `false` + `bad_version` | 清空 |
| 行里缺 `peer_id` | `false` + `bad_peer_id` | 清空 |

一条坏行就整表判坏，不「跳过坏行继续」：悄悄跳过等于把某台设备的密钥无声丢掉。
`upsert()` 在文件损坏时同样直接失败，**不会**顺手把读不懂的表盖掉——覆盖是 `save()` 显式调用的动作，
对应界面上的「重置配对」，不该由一次普通的地址更新触发。

### 每条 §4.5 规矩对应哪条用例

| 规矩（SPEC 原文） | 用例 |
|---|---|
| 换 IP **不重置 `paired`/`first_seen`** | `changeOfIpKeepsPairedAndFirstSeen` |
| ↑ 的对照：新行必须落到输入值（保住的是**合并**给的，不是默认值给的） | `controlStickinessComesFromTheMerge` |
| `endpoints` 最多留 8 个、新地址在前 | `endpointsKeepNewestFirstAndCapAtEight`（断言被挤掉的恰是最旧的 0/1/2，留下的最旧是 3） |
| `manual` 来源粘住、不被自动发现覆盖 | `manualSourceIsNotOverwrittenByDiscovery`（三段：`mdns` 顶不掉 `manual`；留空保住 `pair_qr`；`announce` 正常覆盖） |
| 重装换 `device_id` → 提示归并，**不自动折叠** | `supersedePointsButDoesNotFold` + `controlSupersedeNeedsTheOldRow` |
| 「读坏了」绝不报成「没配对过」 | `controlDamageIsNeverReportedAsEmpty`（8 种畸形输入逐条认码）、`corruptTableIsNotOverwrittenByUpsert` |
| `touch` 只动见过、不动信任字段 | `touchLeavesTrustFieldsAlone` + `controlTouchNeedsAnExistingRow`（认错 peer 要 `not_found` 且不落盘） |
| 密钥不进设备行（§7 的 `device_secrets` 分表意图） | `secretIsNotStoredInADeviceRow`（含正腿：手工把 `secret_hex` 塞回行里，检查器必须认出来）、`removePeerTakesTheSecretWithIt`（删设备连密钥一起删，别人不许连坐） |
| 原子替换、不留临时壳 | `corruptTableIsNotOverwrittenByUpsert` 末尾扫 `trust.json*` 同级文件 |

规模按 QTest 自己的口径说：**34 个槽 = `initTestCase` + `cleanupTestCase` + 32 条真用例**
（19 条互信表 + 13 条码本）。其中名字带 `control` 的有 5 条
（`controlDamageIsNeverReportedAsEmpty`、`controlStickinessComesFromTheMerge`、
`controlTouchNeedsAnExistingRow`、`controlSupersedeNeedsTheOldRow`、
`pairControlConsumedOutranksExpired`）。
另有 3 条互信表用例自带正腿，防止「断言只盯了一个方向」：`secretIsNotStoredInADeviceRow` 手工把
`secret_hex` 塞回设备行、要求检查器认出来；`removePeerTakesTheSecretWithIt` 先证明删除**前**那串
十六进制确实在文件里；`endpointsKeepNewestFirstAndCapAtEight` 同时断言「被挤掉的是 0/1/2」和
「留下最旧的是 3」。码本侧的 `pairUnknownCodeDoesNotWrite` 与 `pairCorruptFileIsRefusedNotClobbered`
各自以「同一个读通道能消费一个好码」收尾，证明拒绝不是「整条路根本不通」。
`-o rep.xml,junitxml` 回读 `tests=34 failures=0`（2026-11-05 21:2x）。

### 这一刀的红腿是真红出来的（不是补出来的）

第一版门跑出来 **19 槽里 2 failed**，两条都是**我的期望写错、实现按 §4.5 没错**：

1. `endpointsKeepNewestFirstAndCapAtEight`：11 个地址封顶 8，我一边写「被挤掉的是最旧的两个」，
   一边又断言 `10.0.0.2` 还在——被挤掉的其实是 0/1/2 三个。改断言，不改实现。
2. `endpointsDedupeWithoutReorderingHistory`：我断言「重复报告同一个地址不许挪到队首」，
   而实现把它挪到队首。**回 SPEC 查过**：§4.5 只写了「新地址在前、最多 8 个」，
   重复地址怎么排**规格没写**——我把它当成规格要求钉住了。既然 `touch()` 的语义是「我刚在这个地址
   见过你」，队首就是「最该先试的地址」，实现是对的；于是把这条改成 `repeatEndpointIsNotDuplicatedAndMovesToTheFront`，
   并在注释里写明这是**本端把规格没写的部分钉成 LRU**，不是规格原文。

这条区别要记着：门红的时候先分清「实现违反了规矩」还是「我发明了规矩」。后者改测试，前者才改代码，
而判别的唯一依据是回读 SPEC 那两行，不是我的直觉。

## 配对码本（§4.1 服务端半边，2026-11-05 第三刀）

`src/lansync_paircodes.{h,cpp}` 的 `PairCodeBook` 只管三件事：**出码**（6 位十进制 + 32B 贡献值）、
**消费**（一次性）、**清扫**（过期行）。它不决定「谁能调 `begin`」——`POST /pair/begin` 只允许
`127.0.0.1` 是传输层的规矩，这边没有 socket，也就没有那条限制可落。

失败一律返回**错误码**（与 `openEnvelope` 同风格）：`bad_code / bad_contribution / bad_ttl /
code_exists / pair_invalid / pair_consumed / pair_expired / read_failed / corrupt / bad_version /
write_failed / rename_failed`。前三个 `pair_*` 就是 SPEC 表里的字面码，将来 HTTP 层直接映射成
401 / 409 / 410；现在没有传输，所以它们是字符串而不是状态码。

`take()` 的判定顺序与桌面 `store.py:267-284` 逐行对齐，错一步都会在界面上说错话：

| 输入 / 磁盘状态 | 返回 | 副作用 |
|---|---|---|
| 形状不是 6 位十进制 | `false` + `pair_invalid` | 不读盘、不写盘 |
| 文件不存在，或表里没有这个码 | `false` + `pair_invalid` | 不写盘（不凭空建文件） |
| 行已 `consumed` | `false` + `pair_consumed` | 不写盘；**先于过期判断** |
| `now > expires_at` | `false` + `pair_expired` | 删掉该行再报错 |
| `now == expires_at` | `true` | 仍有效、正常烧掉（边界是严格大于） |
| 有效且未消费 | `true` + 32B 贡献值 | 先落盘 `consumed=true`，再交出贡献值 |

**调用顺序是调用方的义务**：必须 `take()` 成功之后再 `unwrap_with_pair_code()`（§4.1「一次性消费的
准确边界」）。反着写的在线后果就是同一个 20-bit 的码能被反复拿来试不同的密文。`take()` 能保证的是
「烧码先落盘」：写盘失败就当没消费成功，调用方拿不到贡献值，也不会去解包裹。

| 规矩（SPEC / 桌面实现） | 用例 |
|---|---|
| 码 = 6 位十进制，TTL 默认 300s | `pairIssuePersistsEveryField`（回读磁盘上的 `created_at`/`expires_at`/`consumed`） |
| 一次性消费 | `pairTakeBurnsTheCode`（第二次 `pair_consumed`，且出参被清空） |
| 码错误与码不存在给同一个 401 | `pairUnknownCodeDoesNotWrite`（两种形状都不建文件；最后用真码消费当正腿） |
| 过期 410 且删行 | `pairExpiredCodeAnswersExpiredAndIsDeleted`（删后同码改口 `pair_invalid`，产物字节里也没有它；另签发一个未过期码当正腿） |
| `now == expires_at` 仍有效 | `pairExpiryBoundaryIsStrictlyAfter`、`pairExpireKeepsCodeAtItsOwnExpiry` |
| 已消费先于过期答复 | `pairControlConsumedOutranksExpired`（烧掉后隔很久再试，必须是 `pair_consumed`） |
| 清扫只删真正过了期的行 | `pairExpireSweepsOnlyLapsedRows`（删 1 留 1，留下的能消费） |
| 清扫不凭空建文件 | `pairExpireDoesNotCreateAFile` |
| 坏文件拒绝、绝不盖掉 | `pairCorruptFileIsRefusedNotClobbered`（12 种畸形逐条认码 + 字节不变 + 好样本正腿） |
| 签发的码会变、是 6 位 | `pairGeneratedCodesAreSixDigits`（200 次，另一条腿要求不止一个值） |

**本端钉住的三处规格没写的地方**（照桌面行为，不算新规矩）：

- 同一个码在表里还有行时 `issue` 回 `code_exists` 而不是覆盖——桌面是 `pair_codes.code` 主键冲突，
  覆盖会悄悄作废另一端手里的活码。
- 过期但没清扫的行仍然占着这个码（与主键一致）；调用方按 `engine.py:313` 的习惯先 `expire()` 再出码，
  实际撞上的概率约等于零。
- `generateCode()` 用拒绝采样去掉 `2^32 % 10^6` 的取模偏置，与 `secrets.randbelow(10**6)` 同性质。

### 这一刀的门也能红（2026-11-05 实测）

同一套「重编不碰权威文件」的办法：把 `lansync_paircodes.cpp` 复制到 `%TEMP%\lansync-pair-red\`，
用 ninja 给出的原样编译参数编译，再链接一个临时 `tst_red.exe`（对象文件替换掉
`anki_lansync.lib` 里那一份），`out/build` 一字未动。

| 副本 | 与源文件的差别 | 结果（QTest 槽计数） |
|---|---|---|
| control | 逐字节相同 | 34 passed / 0 failed |
| mutant | `take()` 里 `nowSecs > entry.expiresAt` → `>=`（一处） | 34 槽 / **2 failed** |

红的正是 `pairExpiryBoundaryIsStrictlyAfter` 与 `pairExpireKeepsCodeAtItsOwnExpiry`——就是那两个
「恰好落在 `expires_at` 上」的边界用例，别的都没动。事后回读源文件 SHA-256
`0617d171a164b654c10bbe066d1fbbbf17b1851468042f2cc41411a077884d15`，与动手前相等。

## 配对会话（§4.1 双端，2026-11-05 第四刀）

`src/lansync_pairing.{h,cpp}` 把前面三刀串起来，仍然**不碰网络**：输入输出就是 §4.1 钉死的
请求 `{"pair_code","peer_info","envelope"}` 与响应 `{"peer_info","envelope"}`，§5 的 HTTP 层只负责搬运。
`PeerInfo` 的字段与桌面 `protocol.py:57-101` 一一对应，吃 v1 别名（`id`/`platform`/`sentAt`），
`protocol < 2` 的端按桌面规矩收窄成只支持 `apkg`。键序**不是**线上契约（对端按名解析，
`QJsonDocument` 输出的是排序后的键序），这一点与信封/票据的「键序即协议」正好相反。

两端 API 不对称，是故意的——角色本来就不同：

| 角色 | 调用 | 做什么 |
|---|---|---|
| 展示端（出码） | `begin(now, …)` | 生成 6 位码 + 32B 贡献值，只把码和过期时刻交给界面；贡献值进码本 |
| 展示端（收 commit） | `handleCommit(request, now, …)` | 烧码 → 解包裹 → 解析 `peer_info` → 组合共享密钥 → 写互信表 → 造响应信封 |
| 输入端（扫码/手输） | `makeCommit(code, mine, now, …)` | 用码派生的临时密钥包裹本机 32B 贡献值，拼出请求体 |
| 输入端（收响应） | `finishCommit(code, mine, response, now, …)` | 解响应信封 → 解析 `peer_info` → 组合共享密钥 → 写互信表 |

**顺序规矩只有一条，但它是这一刀的全部理由**：`handleCommit` 里 `take()` 必须排在
`envelopeFromJson()` / `openEnvelope()` / `parsePeerInfo()` 之前。所以畸形信封、解不开的密文、
缺 `device_id` 的 `peer_info` **都会把码烧掉**，重放同一个码只会得到 `pair_consumed`；反过来写
（先解包、失败就把码留着）等于允许同一个约 20 bit 的活码被反复试密文，是 §4.1 所说离线穷举的
**在线**版本。认不出的码不烧任何会话，仍回 `pair_invalid`（码本负责不写盘）。

| 规矩（SPEC §4.1 / 桌面实现） | 用例 |
|---|---|
| 码匹配后先烧再解包；解包失败码也作废 | `controlCommitBurnsTheCodeBeforeUnwrap`（坏密文 `decrypt_failed` 后同码正确报文必须 `pair_consumed`，另带一条新码正腿） |
| 畸形信封一律 `bad_envelope`，且同样烧码 | `malformedEnvelopeIsBadEnvelopeAndBurnsTheCode`（6 种：缺信封、ct 短于 tag、缺 nonce、nonce 非 base64、ts 是字符串、kid 是数字） |
| 坏 `peer_info` 也在取码之后才判 | `peerInfoWithoutDeviceIdBurnsTheCode` |
| 认不出的码不烧活码 | `unknownCodeDoesNotBurnTheLiveOne`（错码 `pair_invalid` 后真码仍能配成） |
| 过期 410，行被删 | `expiredCodeIsReportedAndNeverPaired`（同码第二次改口 `pair_invalid`） |
| 双端从各自贡献值算出**同一个**共享密钥 | `roundTripPairsBothSidesOnTheSameSecret`（比较两根互信表的 `secret_hex`、kid、安全码，而不是只看「配对成功」） |
| 安全码必须重算，不采信响应 | `tamperedResponseIsRejectedAndSecurityCodeIsRecomputed`（响应里塞 `security_code:"dead"`，仍以本端重算值为准；坏响应则 `decrypt_failed` 且不写互信表） |
| `PeerInfo` 往返 + v1 别名 + `protocol<2` 收窄 | `peerInfoRoundTripsAndAcceptsV1Aliases`（含 6 种畸形） |
| 出码是 6 位十进制，贡献值 32B 真进了码本 | `beginMintsAUsableCode` |

**照桌面抄的三处语义**（不是新规矩）：

- `added_via`：展示端记 `pair`、输入端记 `manual`。桌面 `handle_pair_commit` 先 `register_peer(..., "pair")`
  再 `_finish_pairing(via="pair")`；`pair_with` 最后 `register_peer(..., VIA_MANUAL)`，
  sqlite 的 `CASE WHEN added_via='manual' THEN 'manual'` 让 `manual` 粘住（`engine.py:339-353,401-412`）。
- `endpoints` 留空：对端地址只能从 socket 拿（`engine.py:340` 的注释：包内自报地址在 VPN/多网卡下常错），
  配对层只见过报文，补地址是传输层的活。
- 响应里除 `peer_info` / `envelope` 外，桌面还多给 `security_code` 与 `peer_id`；本端
  `PairCommitResult` 也带这两个**本地**值（界面显示 / 打日志用），但输入端一律忽略对端那两份——
  SPEC 钉死的响应形状只有前两项，多出来的当作前向兼容的未知字段。

**本端钉住的两处**：`makeCommit` / `finishCommit` 只收 32B 贡献值（否则 `bad_contribution`），
不替调用方补随机数——贡献值必须是本机新生成的一次性值；`begin` 不返回 `security_code`，
因为 SPEC 规定 `/pair/begin` 的响应里它恒为 `null`，那个字段由传输层拼响应时显式写 `null`。

### 这一刀的门也能红（2026-11-05 实测）

门第一次跑就是绿的（`tests=11 failures=0`：`initTestCase` + 9 条真用例 + `cleanupTestCase`，
名字带 `control` 的 1 条），所以红腿必须离树自证。做法同第三刀：把 `lansync_pairing.cpp`
复制到 `%TEMP%\lansync-pairing-red\`，用 ninja 的原样编译参数重编，再把临时对象换进
`anki_lansync.lib` 的对应位置链接测试程序；`out/build` 与共享源码一字未动。

| 副本 | 与源文件的差别 | 结果 |
|---|---|---|
| control | 逐字节相同（SHA-256 `a726c4f5…33b6`，与共享源文件相等） | 11 槽 / 0 failed |
| mutant | 把 `take()` 整块挪到 `openEnvelope()` 成功之后（解包失败就不烧码） | 11 槽 / **3 failed** |

红的三条正是顺序断言的三个入口：`controlCommitBurnsTheCodeBeforeUnwrap`、
`peerInfoWithoutDeviceIdBurnsTheCode`、`malformedEnvelopeIsBadEnvelopeAndBurnsTheCode`。
`expiredCodeIsReportedAndNeverPaired` 与 `unknownCodeDoesNotBurnTheLiveOne` 保持绿，因为
mutant 里它们本来就走到 `take()`——这也说明红不是「整条通道坏了」。事后回读共享源文件
SHA-256 仍为 `a726c4f5627ad8572eadce0470ddabef4af27fa5e66fe5c026c45595b69233b6`。

## 实现里几个不显然的点

- **`BCRYPT_CHAINING_MODE` 是属性名，`BCRYPT_CHAIN_MODE_GCM` 是它的值**，两个名字差一个 `ING`，
  写成 `BCRYPT_CHAINING_MODE_GCM` 直接 C2065。
- **两种 base64 不能混**：信封 JSON 里的 `nonce` / `ct` 用标准表且保留 `=` 填充；
  `X-Anki-Envelope` 头装的是整段 JSON 的 **urlsafe** 表。向量里 `header_urlsafe_b64` 专门为此存在。
- **键序即协议**：信封是 `kid,ts,nonce,ct`，票据是 `t,v,id,nk,nm,h,p,c`。JSON 解析器不认顺序，
  所以对账必须比字符串而不是比解析后的对象。
- **票据恒为 ASCII**：`asciiJsonString` 复刻 `json.dumps(ensure_ascii=True)`——控制字符走短写法
  （但 `0x0B` 不是 `\v` 短写法的合法输入，Python 那里落 `\u000b`），其余非 ASCII 一律 `\uXXXX` 小写，
  码点 > `0xFFFF` 拆代理对。二维码解码端猜字符集是常态，ASCII 化是唯一稳的办法。
- **`v` / `p` 只接受 JSON 整数**：`"5600"`、`true`、`5600.5` 都是畸形票据而不是可强转的数；
  缺 `v` 一律 `old_protocol`（对齐 Python 的 `data.get("v", 0)`），缺 `p` 才用默认 5600。
- **`pair_code` 是敏感项**：`Ticket` 的调试输出不打它；票据文本只在二维码里出现一次，落日志要截断。
- **`TrustStore` 的时间戳只认 JSON 数字**：`"1700000000"`（字符串）当 0 处理，因为一张写成字符串的
  互信表已经是「别的程序改过它」的信号，强转等于把损坏读成「这台设备没见过」。
- **原子替换用 `QSaveFile`**（与 `src/card_ir_store.cpp:86-94` 同一套）：先在**同目录**写一个临时文件，
  `commit()` 成功才改名顶上；`cancelWriting()` 或进程中途死掉，原文件保持可读。门最后会扫一遍同级
  `trust.json*`，残留壳就是「下次读到上一轮半截文件」那种只能在真机上复现的假象。
- **`removePeer` 删不存在的 peer 返回成功**（同 `CardIrStore::removeIr` 的口径）：界面上重复点删除
  不该弹错误；但 `touch` / `markSuperseded` 认错 peer 要 `not_found`，否则等于凭空造一条信任记录。
- **码本与互信表分文件**：`trust.json` 与 `pair_codes.json` 各自 `load → 改 → QSaveFile`。合成一个文件
  也能省一次读盘，但配对成功那一瞬间是「消费码」和「写设备表」两条写路径同时发生，共用文件就必然
  出现「后写的丢掉先写的」，除非再加一层跨文件事务。
- **贡献值用 base64 严格解码**：`QByteArray::fromBase64` 默认会静默吞掉非法字符，坏行会变成一串
  「看着合法」的短字节；必须用 `fromBase64Encoding(..., AbortOnBase64DecodingErrors)` 再验恰好 32B。
- **`pair_codes.json` 的 `consumed` 只认 JSON 布尔**：`0/1` 是桌面 sqlite 的整数列，不是这份侧车的格式；
  混着收等于给「别的程序改过它」留一条静默通过的路。
- **配对信封不用 `NonceCache`**：桌面 `unwrap_with_pair_code` 同样不传（`crypto.py:72-73`），
  一次性由码本负责——码烧掉之后，重放的信封连解包这一步都到不了。别把 §4.2 的 600s 去重窗口
  照搬到这里，那会让同一个码的两条臂互相干扰。
- **`openEnvelope` 返回空串即失败在这里没有歧义**：贡献值恒为 32B，合法明文不可能是空串，
  所以 `theirs.isEmpty()` 可以安全地当 `decrypt_failed` 用（`handleCommit` / `finishCommit`）。

## §12 免配对直连与 UDP 端口回退（2026-11-30 从 gpui 移植）

- 直连是**协议扩展而不是 v3**：路由、信封、键序和 HKDF 全部不动，只把未配对对端的
  共享密钥来源换成两端公开的常量：
  `HKDF-SHA256(ikm="anki-lan-sync/direct/open-trust/v1", salt="anki-lan-sync/2", info="direct-shared")`
  → `db8936f8…c3d398`，`kid = b2e4e219`（`tests/tst_lansync.cpp` 逐字节钉死，与 gpui / Android 一致）。
  已配对对端仍用协商密钥；`lansync/direct` 默认 true，关闭后公开 kid 立刻被 `secretForKid` 拒绝（fail-closed）。
  **同网段信任，不提供机密性**——不可信网络必须关闭。自动配对扫描在直连模式下跳过。
- `LanDiscovery` 绑定 46000 失败时向 46001/46002 退让，但**广播目标永远是协议固定的 46000**，
  安卓端一行不改就能发现电脑；实际监听端口经 `listenPort()` 显示在同步面板。`tests/tst_lansync_discovery.cpp`
  用独占占用 46000 的方式钉住回退，`tests/tst_lansync_transport.cpp::directModeAcceptsPublicKidAndFailsClosed`
  钉住开关的两条腿。
