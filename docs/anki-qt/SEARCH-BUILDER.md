# 搜索构造器（B31）· JSON 搜索树协议

`anki-gpui` 的「搜索构造器」在 `anki-qt` 上的实现。C++ 侧只把用户的勾选编成
**一份小型 JSON 树**；真正的 `SearchNode` protobuf 和最终搜索串都由 rslib 生成，
所以字段通配符转义、旗标「任意 = NOT flag:0」、模板序号偏移这些规则只在一处生效。

## 数据流

```
SearchBuilderDialog（src/searchbuilder.cpp）
  条件列表 ──searchTreeFromConditions()──▶ QJsonObject
        ──AnkiBackend::buildSearchString()──▶ JSON(QJsonDocument::Compact)
              ──anki_build_search_string_json（backend/src/lib.rs）──▶
                    search_dsl::node_from_json ──▶ SearchNode
                          ──rslib build_search_string（SVC_SEARCH 0）──▶
                                generic.String{ val = 1 }
              ◀── 解码 field 1 ── QString（搜索串）
```

后端入口是 `anki_build_search_string_json`，由 `src/anki_backend.cpp` 在 `load()` 时
`resolve`；dll 缺这颗符号会直接报「dll 比代码旧」。返回值是 `generic.String` 的
protobuf 编码，C++ 侧必须读 field 1，不能把整段回复当 UTF-8（否则会带出前缀
`0x0A`/长度字节）。

## 节点形状

每个节点是一个对象，`kind` 决定其余字段：

| kind | 字段 | 说明 |
| --- | --- | --- |
| `text` | `text` | 任意 Anki 搜索串，交给 rslib 解析 |
| `literal` | `text` | 字面量文本，通配符按字面处理 |
| `tag` | `name` | 标签 |
| `deck` | `name` | 牌组 |
| `notetype` | `name` | 笔记类型 |
| `template` | `ordinal` | 卡片模板序号（0 起） |
| `noteId` | `id` | 单条笔记 ID |
| `noteIds` | `ids`（数组） | 多条笔记 ID |
| `state` | `state` | `new` / `learn` / `review` / `due` / `suspended` / `buried` |
| `flag` | `flag` | `0` 无、`1` 任意、`2` 红 … `8` 紫 |
| `rated` | `days`, `rating` | 最近 N 天、评分（0–4） |
| `added` | `days` | 最近 N 天新增 |
| `edited` | `days` | 最近 N 天编辑 |
| `introduced` | `days` | 最近 N 天引入 |
| `dueOnDay` | `day` | 到期日偏移（0 今天，负数过去） |
| `dueInDays` | `days` | 未来 N 天内到期 |
| `field` | `name`, `text`, `mode` | `mode` = `normal` / `regex` / `nocombining` |
| `fieldName` | `name` | 只按字段名 |
| `dupe` | `notetypeId`, `firstField` | 重复笔记检测 |
| `negated` | `child`（节点） | NOT 这个子节点 |
| `group` | `joiner`, `children`（数组） | `joiner` = `and` / `or`，子节点递归 |

未知 `kind` / `joiner` / `mode` / 状态名 / 评分，一律返回错误串（`anki_build_search_string_json`
的 `code != 0`），不会静默生成半截搜索。

## 条件 → 树的规则

`SearchCondition::orJoin` 把条件按「或者」切段，段内是「并且」：

```
(A AND B) OR (C AND D)
```

- 只有一段：单节点直接作根；多个节点包成 `group{joiner:and}`。
- 多段：根是 `group{joiner:or}`，每段是一个 `group{joiner:and}`（单条件段就用该节点）。
- `negate` 的条件在切段前先包一层 `negated`。

空条件列表返回空对象，表示「还没有条件」，不调用后端。

## 门

`tests/tst_searchbuilder.cpp`（CTest `searchbuilder`，`just check-searchbuilder`）：

- 纯函数：各 kind 的 `toJson()` 形状、`negate`/`orJoin` 的分组结构。
- 真 dll：`deck:Default`、`tag:todo`、`is:due`、普通字段搜索 `*` 转义成 `a\*b`、
  否定输出 `-deck:Default`——证明 JSON 树确实变成了官方 `SearchNode` 并由 rslib 渲染。

## 相关文件

- `src/searchbuilder.{h,cpp}`（独有）：条件模型 + 对话框 + `searchTreeFromConditions()`。
- `src/anki_backend.{h,cpp}`（共享）：`buildSearchString()` 的 dlsym 与 `generic.String` 解码。
- `backend/src/search_dsl.rs`：JSON → `SearchNode`。
- `backend/src/lib.rs`：`anki_build_search_string_json` 入口。
- `src/api.h` / `backend/src/api.rs`：`SVC_SEARCH` 与 `SEARCH_BUILD_SEARCH_STRING` 常量。
- `tests/tst_searchbuilder.cpp`、`CMakeLists.txt`、`justfile`：门与配方。
