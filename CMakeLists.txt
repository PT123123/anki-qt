cmake_minimum_required(VERSION 3.24)
project(anki_qt LANGUAGES CXX)

# The .rc resource embeds the app icon in the exe (Explorer/taskbar); the qrc
# feeds the same icon to QApplication::setWindowIcon (title bar). Both are
# generated/copied from assets/app.ico so there is only one source of truth.
if(WIN32)
    enable_language(RC)
    file(TO_NATIVE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/assets/app.ico" ANKI_APP_ICON_NATIVE)
    string(REPLACE "\\" "\\\\" ANKI_APP_ICON_NATIVE "${ANKI_APP_ICON_NATIVE}")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/src/app.rc.in" "${CMAKE_BINARY_DIR}/app.rc" @ONLY)
    set(ANKI_APP_RESOURCE "${CMAKE_BINARY_DIR}/app.rc")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

if(MSVC)
    add_compile_options(/utf-8)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Widgets Test Svg Multimedia Concurrent Network)

set(ANKI_DESKTOP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../anki-desktop")
file(TO_CMAKE_PATH "${ANKI_DESKTOP_ROOT}" ANKI_DESKTOP_ROOT)

# The Rust side is built by cargo (justfile recipe `backend`); this project only
# loads it at runtime, so no import library is needed.
set(ANKI_CXX_DLL "" CACHE FILEPATH "Absolute path to anki_cxx.dll produced by cargo")
if(NOT ANKI_CXX_DLL)
    set(ANKI_CXX_DLL "${ANKI_DESKTOP_ROOT}/out/rust/debug/anki_cxx.dll")
endif()
file(TO_CMAKE_PATH "${ANKI_CXX_DLL}" ANKI_CXX_DLL)

get_filename_component(QT_BIN_DIR "${Qt6_DIR}/../../../bin" ABSOLUTE)

# WebView2 SDK is vendored from the NuGet package (build/native/<arch>/WebView2Loader.dll.lib),
# so the card pane costs no extra runtime download and no QtWebEngine.
set(WEBVIEW2_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2-sdk/build/native")
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(WEBVIEW2_ARCH_DIR "${WEBVIEW2_ROOT}/x64")
else()
    set(WEBVIEW2_ARCH_DIR "${WEBVIEW2_ROOT}/x86")
endif()
if(NOT EXISTS "${WEBVIEW2_ARCH_DIR}/WebView2Loader.dll.lib")
    message(FATAL_ERROR "WebView2 loader import library missing under ${WEBVIEW2_ARCH_DIR}")
endif()
configure_file("${WEBVIEW2_ARCH_DIR}/WebView2Loader.dll" "${CMAKE_BINARY_DIR}/WebView2Loader.dll" COPYONLY)

macro(anki_test name)
    add_test(NAME ${name} COMMAND ${ARGN})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT_BIN_DIR}")
endmacro()

add_library(anki_core STATIC
    src/proto_wire.cpp
    src/deck_codec.cpp
    src/sched_codec.cpp
    src/stats_codec.cpp
    src/deckoptions.cpp
    src/anki_backend.cpp
    src/audio_player.cpp
    src/voice_recorder.cpp
    src/card_host.cpp
    src/cardlink.cpp
    src/notelink.cpp
    src/savedsearch.cpp
    src/searchbuilder.cpp
    src/reviewactions.cpp
    src/reviewshortcut.cpp
    src/typeanswer.cpp
    src/flaglabels.cpp
    src/addons.cpp
    src/filtereddeck.cpp
    src/fsrssim.cpp
    src/imageocclusion.cpp
)
target_include_directories(anki_core PUBLIC src "${WEBVIEW2_ROOT}/include")
target_link_libraries(anki_core PUBLIC Qt6::Core Qt6::Widgets Qt6::Multimedia Qt6::Concurrent
    "${WEBVIEW2_ARCH_DIR}/WebView2Loader.dll.lib" ole32)

add_executable(anki-qt WIN32 src/main.cpp src/reviewer.cpp src/browser.cpp src/editor.cpp src/settings.cpp src/stats.cpp src/cardinfo.cpp src/ankiconnect.cpp src/lansync_ui.cpp src/addon_tools.cpp src/corner_review.cpp src/notetypes.cpp src/customstudy.cpp src/icons.qrc ${ANKI_APP_RESOURCE})
target_link_libraries(anki-qt PRIVATE anki_core anki_lantransport Qt6::Widgets)
target_compile_definitions(anki-qt PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")

enable_testing()

add_executable(tst_proto_wire tests/tst_proto_wire.cpp)
target_link_libraries(tst_proto_wire PRIVATE anki_core Qt6::Test)
anki_test(proto_wire tst_proto_wire)
set_tests_properties(proto_wire PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(tst_backend tests/tst_backend.cpp)
target_link_libraries(tst_backend PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_backend PRIVATE
    ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}"
    ANKI_DESKTOP_ROOT="${ANKI_DESKTOP_ROOT}")
anki_test(backend tst_backend)
set_tests_properties(backend PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/probe-collection"
)

add_executable(tst_editor tests/tst_editor.cpp)
target_link_libraries(tst_editor PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_editor PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(editor tst_editor)
set_tests_properties(editor PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/editor-collection"
)

add_executable(tst_csv tests/tst_csv.cpp)
target_link_libraries(tst_csv PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_csv PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(csv tst_csv)
set_tests_properties(csv PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/csv-collection"
)

# B47 · collection maintenance: check_database / create_backup / check_media /
# trash+restore / empty cards, wire codecs plus a real dll round trip.
add_executable(tst_maintenance tests/tst_maintenance.cpp)
target_link_libraries(tst_maintenance PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_maintenance PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(maintenance tst_maintenance)
set_tests_properties(maintenance PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/maintenance-collection"
)

# B48 · tag maintenance: tag_tree decode, rename prefix, reparent and clear
# unused tags, against the real dll.
add_executable(tst_tags tests/tst_tags.cpp)
target_link_libraries(tst_tags PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_tags PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(tags tst_tags)
set_tests_properties(tags PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/tags-collection"
)

add_executable(tst_api_index tests/tst_api_index.cpp)
target_link_libraries(tst_api_index PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_api_index PRIVATE
    ANKI_DESKTOP_ROOT="${ANKI_DESKTOP_ROOT}"
    ANKI_API_RS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/backend/src/api.rs")
anki_test(api_index tst_api_index)
set_tests_properties(api_index PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# WebView2 needs a real HWND, so this one does not run offscreen; it asserts the
# DOM that the render process actually produced, read back through ExecuteScript.
add_executable(tst_card_host tests/tst_card_host.cpp)
target_link_libraries(tst_card_host PRIVATE anki_core Qt6::Test)
add_test(NAME card_host COMMAND tst_card_host)
set_tests_properties(card_host PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT_BIN_DIR};PATH=path_list_prepend:${CMAKE_BINARY_DIR}"
    ENVIRONMENT "ANKI_QT_DATA_DIR=${CMAKE_BINARY_DIR}/card-host-profile"
    TIMEOUT 180
)

# Packaged-artifact check (docs/anki-qt/PACKAGING.md). Deliberately has no
# ANKI_CXX_DLL_DEFAULT: it only loads the dll sitting next to itself, so it
# passes only when the dist folder is actually complete.
add_executable(anki-qt-smoke tools/smoke_main.cpp)
target_link_libraries(anki-qt-smoke PRIVATE anki_core)

# Card IR reader + QPainter renderer (docs/anki-qt/CARD-IR.md). Deliberately
# does NOT link anki_core: this path must stay free of WebView2 so the IR
# rendering can be proven to create no browser instance.
add_library(anki_ir STATIC
    src/ir_card.cpp
    src/ir_card_widget.cpp
    src/card_ir_store.cpp
)
target_include_directories(anki_ir PUBLIC src)
target_link_libraries(anki_ir PUBLIC Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Svg)

# Screenshot tool for the QA comparison gate: renders every fixture face and
# variant to PNG so it can be diffed against the compile-time Chromium shots.
add_executable(font_probe tools/font_probe.cpp)
target_link_libraries(font_probe PRIVATE Qt6::Gui)

add_executable(ir_card_shots tools/ir_card_shots.cpp)
target_link_libraries(ir_card_shots PRIVATE anki_ir Qt6::Widgets)

# QA gate: diffs the native rendering against the compile-time Chromium shots.
# Region aware (background / box / text / image / widget), each region with
# its own budget, so antialiasing noise in a text run cannot hide a wrong
# card background.
add_executable(ir_card_compare tools/ir_card_compare.cpp)
target_link_libraries(ir_card_compare PRIVATE anki_ir Qt6::Widgets)

# The offscreen platform plugin ships no system fonts, so every headless run
# has to point QT_QPA_FONTDIR at the real font directory. Without it the
# renderer silently falls back to tofu boxes and the QA screenshots are
# worthless.
if(WIN32)
    set(ANKI_SYSTEM_FONT_DIR "$ENV{WINDIR}/Fonts" CACHE PATH "System font directory used by QT_QPA_FONTDIR")
else()
    set(ANKI_SYSTEM_FONT_DIR "" CACHE PATH "System font directory used by QT_QPA_FONTDIR")
endif()

# Gate for the IR reader and the renderer. Offscreen: the IR carries resolved
# styles and absolute rects, so no browser and no real window are involved.
add_executable(tst_ir_card tests/tst_ir_card.cpp)
target_link_libraries(tst_ir_card PRIVATE anki_ir Qt6::Test)
target_compile_definitions(tst_ir_card PRIVATE
    ANKI_QT_IR_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/card-ir")
anki_test(ir_card tst_ir_card)
set_tests_properties(ir_card PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_FONTDIR=${ANKI_SYSTEM_FONT_DIR}")

# Gate for the IR sidecar store: atomic replace, corruption detection,
# staleness detection and the fallback contract. Runs on a temporary
# directory, so it never touches a real collection.
add_executable(tst_card_ir_store tests/tst_card_ir_store.cpp)
target_link_libraries(tst_card_ir_store PRIVATE anki_ir Qt6::Test)
anki_test(card_ir_store tst_card_ir_store)
set_tests_properties(card_ir_store PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Pronunciation path. Two layers, both real: the wire split that turns a
# rendered face into text + AV tags (extract_av_tags, TTS voices, the
# write_tts_stream request), and the native player's queue/termination
# behaviour driven by generated 120 ms WAVs. Offscreen: no window is needed,
# and an unavailable audio device is exercised through the error path rather
# than skipped silently.
add_executable(tst_audio tests/tst_audio.cpp)
target_link_libraries(tst_audio PRIVATE anki_core Qt6::Test)
anki_test(audio tst_audio)
set_tests_properties(audio PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# B4/B6 shell drive inside a real window: QTest injects the clicks and the keys,
# the card assertions read the DOM back through the WebView2 host, so this one
# cannot run offscreen either. reviewer.cpp / browser.cpp are compiled straight
# into the test binary (they live outside anki_core), which keeps the shipped
# target's source list untouched.
add_executable(tst_window_e2e tests/tst_window_e2e.cpp src/reviewer.cpp src/browser.cpp src/cardinfo.cpp src/editor.cpp src/settings.cpp)
target_link_libraries(tst_window_e2e PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_window_e2e PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
add_test(NAME window_e2e COMMAND tst_window_e2e)
set_tests_properties(window_e2e PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT_BIN_DIR};PATH=path_list_prepend:${CMAKE_BINARY_DIR}"
    ENVIRONMENT "ANKI_QT_DATA_DIR=${CMAKE_BINARY_DIR}/window-e2e-profile;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/window-e2e-collection"
    TIMEOUT 420
)

# B8 · 局域网同步 v2 的协议核心（docs/anki-qt/LAN-SYNC.md）。不链 anki_core：
# 这一层只碰字节，将来挂 UI / 传输时再决定链哪儿。AES-GCM 走系统 CNG（bcrypt），
# HKDF / HMAC / SHA-256 走 Qt，不引 OpenSSL 也不引新的运行时。
set(ANKI_LAN_SYNC_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../docs/lan-sync")
file(TO_CMAKE_PATH "${ANKI_LAN_SYNC_ROOT}" ANKI_LAN_SYNC_ROOT)

add_library(anki_lansync STATIC
    src/lansync.cpp
    src/lansync_store.cpp
    src/lansync_paircodes.cpp
    src/lansync_pairing.cpp
)
target_include_directories(anki_lansync PUBLIC src)
target_link_libraries(anki_lansync PUBLIC Qt6::Core bcrypt)

# B20 · LAN sync transport: threaded HTTP surface + UDP discovery + the node
# coordinator (identity / standing ticket / auto-pair scan / B21 rounds).
# Reaches rslib through anki_core's AnkiBackend for the apkg legs.
add_library(anki_lantransport STATIC
    src/lansync_server.cpp
    src/lansync_client.cpp
    src/lansync_discovery.cpp
    src/lansync_node.cpp
)
target_include_directories(anki_lantransport PUBLIC src)
target_link_libraries(anki_lantransport PUBLIC anki_lansync anki_core Qt6::Network ws2_32)

# 第三方实现门：C++ 自己从固定输入重算，与 docs/lan-sync/vectors.json（由桌面 Python
# 生成、安卓 JVM 测试也吃同一份）逐字节对账。权威文件读不到就 FAIL —— 静默跳过等于没有门。
add_executable(tst_lansync tests/tst_lansync.cpp)
target_link_libraries(tst_lansync PRIVATE anki_lansync Qt6::Test)
target_compile_definitions(tst_lansync PRIVATE
    ANKI_QT_LANSYNC_VECTORS="${ANKI_LAN_SYNC_ROOT}/vectors.json")
anki_test(lansync tst_lansync)
set_tests_properties(lansync PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# B8 第二刀 · 互信表落盘（SPEC-v2 §4.5，docs/anki-qt/LAN-SYNC.md）。整表跑在 QTemporaryDir 上，
# 不碰收集目录也不碰库，所以 offscreen 就够；它守的是「损坏绝不报成空表」这类静默丢历史的坑。
add_executable(tst_lansync_store tests/tst_lansync_store.cpp)
target_link_libraries(tst_lansync_store PRIVATE anki_lansync Qt6::Test)
anki_test(lansync_store tst_lansync_store)
set_tests_properties(lansync_store PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# B8 第四刀 · 配对会话编排（SPEC-v2 §4.1 双端）：出码 → commit → 双端同密钥入库。
# 不需要网络：请求/响应就是 §4.1 钉死的那两个 JSON 形状，传输层（§5）另做。
# 它守的是「码一匹配就烧，然后再解包裹」这条一次性边界。
add_executable(tst_lansync_pairing tests/tst_lansync_pairing.cpp)
target_link_libraries(tst_lansync_pairing PRIVATE anki_lansync Qt6::Test)
anki_test(lansync_pairing tst_lansync_pairing)
set_tests_properties(lansync_pairing PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# B12 · 统计窗口（Review Heatmap + True Retention 插件移植）：真实后端往返 ——
# 建库 → 写卡 → 答卡 → graphs()/card_stats() 解码断言；True Retention 不计新卡
# 首答，非零保持率走手编 wire fixture 断解码。offscreen，收集目录一次性。
add_executable(tst_stats tests/tst_stats.cpp)
target_link_libraries(tst_stats PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_stats PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(stats tst_stats)
set_tests_properties(stats PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/stats-collection"
)

# B15 · AnkiConnect 本地 HTTP API：真 dll + 真 socket——起后端与服务器（端口 0），
# QTcpSocket 发原始 HTTP 断 JSON 响应（动作子集 / 畸形输入 / 旧版本拒绝 / 媒体写入）。
# offscreen：QTcpServer 不需要窗口；事件循环在每条请求期间由 QEventLoop 驱动。
add_executable(tst_ankiconnect tests/tst_ankiconnect.cpp src/ankiconnect.cpp)
target_link_libraries(tst_ankiconnect PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_ankiconnect PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(ankiconnect tst_ankiconnect)
set_tests_properties(ankiconnect PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/ankiconnect-collection"
)

# B16 · 双链 [[卡片id]]：消息解码/搜索式纯函数 + 真 dll 回链往返 + 真 WebView2 里
# 的链接脚本（DOM 读回、点击 postMessage 带回精确 64 位 id）。WebView2 要真窗口，
# 所以这道门不能 offscreen。
add_executable(tst_cardlink tests/tst_cardlink.cpp)
target_link_libraries(tst_cardlink PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_cardlink PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
add_test(NAME cardlink COMMAND tst_cardlink)
set_tests_properties(cardlink PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT_BIN_DIR};PATH=path_list_prepend:${CMAKE_BINARY_DIR}"
    ENVIRONMENT "ANKI_QT_DATA_DIR=${CMAKE_BINARY_DIR}/cardlink-profile;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/cardlink-collection"
    TIMEOUT 180
)

# 双链（笔记级 wikilink，[[笔记首字段]]）：解析/解码纯函数 + 真 dll 的出链与
# 回链图谱 + 真 WebView2 里的标题链接脚本（DOM 读回、点击 postMessage 带回标题）。
# WebView2 要真窗口，所以这道门不能 offscreen。
add_executable(tst_notelink tests/tst_notelink.cpp)
target_link_libraries(tst_notelink PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_notelink PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
add_test(NAME notelink COMMAND tst_notelink)
set_tests_properties(notelink PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT_BIN_DIR};PATH=path_list_prepend:${CMAKE_BINARY_DIR}"
    ENVIRONMENT "ANKI_QT_DATA_DIR=${CMAKE_BINARY_DIR}/notelink-profile;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/notelink-collection"
    TIMEOUT 180
)

# B17-B19 · Speed Focus / Frozen Fields / 最近评分的判定逻辑是纯函数，
# offscreen 快 gate；真窗口腿（自动翻面、固定字段连续添加）在 window_e2e。
add_executable(tst_addons tests/tst_addons.cpp)
target_link_libraries(tst_addons PRIVATE anki_core Qt6::Test)
anki_test(addons tst_addons)
set_tests_properties(addons PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# B30 · 保存搜索 + 搜索历史：保存搜索走集合 config 表的官方 savedFilters 键，
# 手写 protobuf 必须让真后端真的写进去再读回来；搜索历史落在临时 ini 文件里，
# 不碰用户偏好。offscreen：这两层都不需要窗口。
add_executable(tst_savedsearch tests/tst_savedsearch.cpp)
target_link_libraries(tst_savedsearch PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_savedsearch PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(savedsearch tst_savedsearch)
set_tests_properties(savedsearch PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/savedsearch-collection"
)

# B20 · 传输门：同进程两个真 LanSyncNode——免码自动配对收敛、错码 401、/info 票据、
# 未知 kid 403。offscreen；不经真实广播（发现包编解码单独有门）。
add_executable(tst_lansync_transport tests/tst_lansync_transport.cpp)
target_link_libraries(tst_lansync_transport PRIVATE anki_lantransport Qt6::Test)
anki_test(lansync_transport tst_lansync_transport)
set_tests_properties(lansync_transport PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# B20 · 发现门：announce 包与安卓编码兼容、双 magic 解码、垃圾拒绝、地址规则、
# 回环 UDP 真到达。offscreen。
add_executable(tst_lansync_discovery tests/tst_lansync_discovery.cpp)
target_link_libraries(tst_lansync_discovery PRIVATE anki_lantransport Qt6::Test)
anki_test(lansync_discovery tst_lansync_discovery)
set_tests_properties(lansync_discovery PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# B21 · 数据面门：两个真节点 + 两个真收集——自动配对后 push/pull 收敛、
# 删除不传播（apkg 语义 §6.1）。真 dll，轮次可能整库导出，超时放宽。
add_executable(tst_lansync_round tests/tst_lansync_round.cpp)
target_link_libraries(tst_lansync_round PRIVATE anki_lantransport Qt6::Test)
target_compile_definitions(tst_lansync_round PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(lansync_round tst_lansync_round)
set_tests_properties(lansync_round PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    TIMEOUT 420
)

# B20/B21 · 互通探针：Python 台架（tools/lansync_e2e.py 的 arm_cpp）拉起本进程，
# 对 C++ 节点跑配对与 apkg 往返——无真机条件下最强的跨实现证明。
add_executable(lansync-probe tools/lansync_probe_main.cpp)
target_link_libraries(lansync-probe PRIVATE anki_lantransport anki_core)
target_compile_definitions(lansync-probe PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")

# B32 · Reviewer note-level actions ported from anki-gpui (mark / bury / suspend the
# whole note, plus set due date). Real dll against a throwaway collection: the hand
# written protobuf must make rslib actually bury/suspend every card of the note.
# Offscreen: no window is involved.
add_executable(tst_reviewactions tests/tst_reviewactions.cpp)
target_link_libraries(tst_reviewactions PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_reviewactions PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(reviewactions tst_reviewactions)
set_tests_properties(reviewactions PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/reviewactions-collection"
)

# B31 · Search builder ported from anki-gpui. Conditions → JSON tree is pure; the
# JSON tree → search string leg goes through the real dll so the hand written tree
# must become the official SearchNode and be rendered by rslib's build_search_string.
# Offscreen: the dialog itself is not shown here.
add_executable(tst_searchbuilder tests/tst_searchbuilder.cpp)
target_link_libraries(tst_searchbuilder PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_searchbuilder PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(searchbuilder tst_searchbuilder)
set_tests_properties(searchbuilder PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/searchbuilder-collection"
)

# B33 · Reviewer symbol shortcuts ported from anki-gpui (- bury card, = bury note,
# ! suspend note, @ suspend card, * mark note, M actions menu). Pure message
# decoding + script shape; no dll and no window.
add_executable(tst_reviewshortcut tests/tst_reviewshortcut.cpp)
target_link_libraries(tst_reviewshortcut PRIVATE anki_core Qt6::Test)
anki_test(reviewshortcut tst_reviewshortcut)
set_tests_properties(reviewshortcut PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# B34 · Card flag labels ported from anki-gpui: the collection's `flagLabels`
# config is a {"1":..,"7":..} JSON object; missing/blank entries fall back to
# the defaults. Real dll against a throwaway collection.
add_executable(tst_flaglabels tests/tst_flaglabels.cpp)
target_link_libraries(tst_flaglabels PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_flaglabels PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(flaglabels tst_flaglabels)
set_tests_properties(flaglabels PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/flaglabels-collection"
)

# B49 · Deck management ported from anki-gpui (rename / move / unbury / per-deck
# export) plus filtered-deck classification. Wire codecs first, then the same
# operations against a throwaway collection.
add_executable(tst_decks tests/tst_decks.cpp)
target_link_libraries(tst_decks PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_decks PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(decks tst_decks)
set_tests_properties(decks PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/decks-collection"
)

# B50 · Native tag find/replace (tags.find_and_replace_tag). Wire codec including
# the empty-replacement delete arm, then literal / regex / case / delete against
# the real dll.
add_executable(tst_replacetags tests/tst_replacetags.cpp)
target_link_libraries(tst_replacetags PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_replacetags PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(replacetags tst_replacetags)
set_tests_properties(replacetags PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/replacetags-collection"
)

# B51 · Browser card-level batch actions ported from anki-gpui: set flag, move to
# deck, reposition new cards, grade now. Wire codecs then a real card round trip.
add_executable(tst_browserops tests/tst_browserops.cpp)
target_link_libraries(tst_browserops PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_browserops PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(browserops tst_browserops)
set_tests_properties(browserops PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/browserops-collection"
)

# B52 · Change note type ported from anki-gpui: get_change_notetype_info → mapping
# → change_notetype. Wire mapping (-1 blank / literal 0) then a real note swap.
add_executable(tst_notetype tests/tst_notetype.cpp)
target_link_libraries(tst_notetype PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_notetype PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(notetype tst_notetype)
set_tests_properties(notetype PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/notetype-collection"
)

add_executable(tst_changenote tests/tst_changenote.cpp)
target_link_libraries(tst_changenote PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_changenote PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(changenote tst_changenote)
set_tests_properties(changenote PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/changenote-collection"
)

# B53 · JSON notes import (39/9) plus missing-media note actions (check_media →
# missing_media_notes → browse/tag). Wire codec then a real collection.
add_executable(tst_mediajson tests/tst_mediajson.cpp)
target_link_libraries(tst_mediajson PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_mediajson PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(mediajson tst_mediajson)
set_tests_properties(mediajson PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/mediajson-collection"
)

# B55 · typing answer: marker parsing / question+answer substitution / message
# contract offscreen, then compare_answer + extract_cloze_for_typing against
# the real dll.
add_executable(tst_typeanswer tests/tst_typeanswer.cpp)
target_link_libraries(tst_typeanswer PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_typeanswer PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(typeanswer tst_typeanswer)
set_tests_properties(typeanswer PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/typeanswer-collection"
)

# B56 · custom study: request/defaults wire round trip, then the real dll must
# extend today's limits and create a filtered deck. Also renders the dialog once
# offscreen so a broken layout fails the gate instead of shipping.
add_executable(tst_customstudy tests/tst_customstudy.cpp src/customstudy.cpp)
target_link_libraries(tst_customstudy PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_customstudy PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(customstudy tst_customstudy)
set_tests_properties(customstudy PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/customstudy-collection"
)

# B57 · FSRS simulator: request/review/workload wire contract, both scheduler
# calls against the real dll, and one offscreen render per mode.
add_executable(tst_fsrssim tests/tst_fsrssim.cpp)
target_link_libraries(tst_fsrssim PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_fsrssim PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(fsrssim tst_fsrssim)
set_tests_properties(fsrssim PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/fsrssim-collection"
)

# B59 · filtered deck creation: request keeps the template's scheduler defaults,
# the real dll builds a filtered deck, and the dialog renders offscreen.
add_executable(tst_filtereddeck tests/tst_filtereddeck.cpp)
target_link_libraries(tst_filtereddeck PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_filtereddeck PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(filtereddeck tst_filtereddeck)
set_tests_properties(filtereddeck PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/filtereddeck-collection"
)

# B63 · Image Occlusion creator: cloze payload encoding, a real dll note, and an
# offscreen dialog that must gate Save until an image and a shape exist.
add_executable(tst_imageocclusion tests/tst_imageocclusion.cpp)
target_link_libraries(tst_imageocclusion PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_imageocclusion PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
anki_test(imageocclusion tst_imageocclusion)
set_tests_properties(imageocclusion PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/imageocclusion-collection"
)
