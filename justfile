# anki-qt entry points. Thin on purpose: the work lives in CMakeLists.txt and
# backend/ (cargo). `just --list` shows only the last comment line above a recipe.
#
# cppqt6 == C++ Qt6. The Rust core is reached over anki's protobuf service
# surface through backend/'s cdylib; anki-desktop/'s rslib is never modified.

set shell := ["powershell.exe", "-NoLogo", "-NoProfile", "-Command"]

QT := "C:/Qt/6.8.3/msvc2022_64"
BUILD := "out/build"
VSSH := "C:/Program Files/Microsoft Visual Studio/2022/Community/Common7/Tools/Launch-VsDevShell.ps1"
PROBE_EXE := "../anki-desktop/out/rust/debug/anki-probe.exe"

# commands needing cl.exe on PATH run inside a developer shell
devshell := "& '" + VSSH + "' -Arch amd64 -HostArch amd64 -SkipAutomaticLocation; "

default:
    @just --list

# Compile the Rust cdylib and probe (no ninja, no Python)
backend:
    cd backend; cargo build

# Gate: fresh collection -> add deck -> read the deck back
probe: backend
    & "{{PROBE_EXE}}"

# Configure CMake with Ninja + MSVC
configure:
    {{devshell}} cmake -S . -B {{BUILD}} -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH={{QT}}

# Compile the Qt shell and every registered test binary
compile:
    {{devshell}} cmake --build {{BUILD}}

# Compile a single target (e.g. just build tst_ir_card)
build target="all":
    {{devshell}} cmake --build {{BUILD}} --target {{target}}

# Gate: the Card IR reader and the QPainter renderer (no browser involved)
check-ir:
    {{devshell}} ctest --test-dir {{BUILD}} -R "ir_card|card_ir_store" --output-on-failure

# Build the native layout kernel (Rust + Taffy, standalone crate)
layout:
    cd native-layout; cargo build --release

# Gate: the layout kernel reproduces the compile-time block geometry
check-layout:
    cd native-layout; cargo test --release

# Report: how far the layout kernel drifts from the compile-time rects
#   just layout-report [fixture] [width]
layout-report fixture="docs/native-card-render/fixtures/JLPT-NEW.card.json" width="800":
    cd native-layout; cargo run --release --bin ir_layout_report -- "{{fixture}}" --widths {{width}}

# Render every IR fixture face/variant to PNG for the QA comparison
shots fixture="tests/data/card-ir" out="out/ir-shots":
    {{devshell}} & "{{BUILD}}/ir_card_shots.exe" "{{fixture}}" "{{out}}"

# QA gate: diff the native rendering against the compile-time Chromium shots.
# Needs the media folder of the compiled bundle (fonts, images) and the
# hoisted assets; both come out of the compiler run.
#   just check-qa <media-dir> [fixture-dir] [out-dir]
check-qa media fixtures="docs/native-card-render/fixtures" out="out/ir-shots":
    {{devshell}} & "{{BUILD}}/ir_card_shots.exe" "{{fixtures}}" "{{out}}" --media "{{media}}" --assets "{{fixtures}}/assets"
    {{devshell}} & "{{BUILD}}/ir_card_compare.exe" --reference "{{fixtures}}/screenshots" --rendered "{{out}}" --ir "{{fixtures}}" --report "{{out}}/report.json" --diff "{{out}}/diff"

# Gates: wire codec vs official protobuf, index reconciliation, live backend
check:
    {{devshell}} ctest --test-dir {{BUILD}} -R "proto_wire|api_index" --output-on-failure

# Gate that loads anki_cxx.dll for real
check-backend:
    {{devshell}} ctest --test-dir {{BUILD}} -R "backend" --output-on-failure

# Gate that opens a real window: WebView2 needs an HWND, so it cannot run offscreen
check-card:
    {{devshell}} ctest --test-dir {{BUILD}} -R "card_host" --output-on-failure

# Gate that drives the real reviewer / browser windows in-process (B4/B6 shell paths)
check-e2e:
    {{devshell}} ctest --test-dir {{BUILD}} -R "window_e2e" --output-on-failure

# Gate for card audio: AV-tag decode, marker script, message contract, native player
check-audio:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^audio$" --output-on-failure

# Gate for the LAN sync v2 protocol core: recomputes docs/lan-sync/vectors.json with a
# third implementation (C++), so it is the interop check between Python and Kotlin.
check-lansync:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^lansync$" --output-on-failure

# Gate for the LAN sync trust table (SPEC-v2 §4.5) and the pairing code book (§4.1):
# on-disk sidecar semantics only, everything runs on a QTemporaryDir, so it never
# touches a real collection.
check-lansync-store:
    {{devshell}} ctest --test-dir {{BUILD}} -R "lansync_store" --output-on-failure

# Gate for the pairing session orchestration (SPEC-v2 §4.1, both ends): mint a code,
# run commit through both C++ halves, then assert both trust tables landed on the same
# secret. Holds the one-shot boundary — the code is burned before the envelope is opened.
check-lansync-pairing:
    {{devshell}} ctest --test-dir {{BUILD}} -R "lansync_pairing" --output-on-failure

# Gate for the stats window slice (B12): real backend round-trip into graphs() /
# card_stats(), plus hand-encoded wire fixtures for the retention decode.
check-stats:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^stats$" --output-on-failure

# Gate for the reviewer note-level actions (B32): mark/bury/suspend the whole note
# plus set due date, real dll against a throwaway collection. Offscreen.
check-reviewactions:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^reviewactions$" --output-on-failure

# Gate for the reviewer symbol shortcuts (B33): message decoding for - / = / ! / @ / * / M.
check-reviewshortcut:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^reviewshortcut$" --output-on-failure

# Gate for the card flag labels (B34): collection `flagLabels` config round trip.
check-flaglabels:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^flaglabels$" --output-on-failure

# Gate for deck management (B49): rename / move / unbury / per-deck export and
# filtered-deck classification, codecs plus a real dll against a throwaway collection.
check-decks:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^decks$" --output-on-failure

# Gate for tag find/replace (B50): wire codec incl. the delete arm, then literal /
# regex / case / delete against the real dll.
check-replacetags:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^replacetags$" --output-on-failure

# Gate for the browser card batch actions (B51): flag / move deck / reposition /
# grade now, codecs plus a real card against a throwaway collection.
check-browserops:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^browserops$" --output-on-failure

# Gate for change note type (B52): info/mapping codec then a real note swap.
check-changenote:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^changenote$" --output-on-failure

# Gate for JSON import and missing-media note actions (B53).
check-mediajson:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^mediajson$" --output-on-failure

# Gate for note type management (B54): full Notetype wire round trip then
# rename/field-edit, stock add and remove against the real dll.
check-notetype:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^notetype$" --output-on-failure

# Gate for the search builder (B31): conditions → JSON tree (pure) and JSON tree
# → rslib search string through the real dll. Offscreen.
check-searchbuilder:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^searchbuilder$" --output-on-failure

# Gate for typing answer (B55): marker/substitution/message contract, then
# compare_answer + extract_cloze_for_typing against the real dll. Offscreen.
check-typeanswer:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^typeanswer$" --output-on-failure

# Gate for custom study (B56): request/defaults wire round trip, real dll limit
# extension + filtered-deck creation, and one offscreen dialog render.
check-customstudy:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^customstudy$" --output-on-failure

# Gate for the FSRS simulator (B57): request/review/workload wire contract, both
# scheduler calls against the real dll, and one offscreen render per mode.
check-fsrssim:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^fsrssim$" --output-on-failure

# Gate for filtered deck creation (B59): template-preserving request encoding,
# real dll create/rebuild, and one offscreen dialog render.
check-filtereddeck:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^filtereddeck$" --output-on-failure

# Gate for the Image Occlusion creator (B63): cloze payload encoding, a real
# dll note through ImageOcclusionService, and an offscreen dialog render.
check-imageocclusion:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^imageocclusion$" --output-on-failure

# Gate for the AnkiConnect local API (B15): real backend + real socket round-trips
# over the JSON protocol (action subset, malformed input, legacy-version refusal).
check-ankiconnect:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^ankiconnect$" --output-on-failure

# Gate for the [[cardId]] wikilinks (B16): decoder/query pure functions, real-dll
# backlink round-trip, and the link script inside a real WebView2 window.
check-cardlink:
    {{devshell}} ctest --test-dir {{BUILD}} -R "^cardlink$" --output-on-failure

# Everything, including the windowed card gate
check-all:
    {{devshell}} ctest --test-dir {{BUILD}} --output-on-failure

# Everything that can fail offline. Deliberately *not* a hand-written list of
# gates: `ir_card` / `card_ir_store` landed and `just verify` kept printing green
# while skipping them, because verify enumerated the old four. Anything registered
# with add_test() now runs, so a new gate cannot be forgotten by the entry point.
verify: probe compile check-all check-layout

# Launch the built app only; never falls back to building. An optional
# package path is passed through, so `just run deck.apkg` imports on startup.
run *args:
    $env:PATH = "{{QT}}/bin;" + $env:PATH; & "{{BUILD}}/anki-qt.exe" {{args}}

# Assemble out/dist/anki-qt (Release) and prove it self-contained by running
# anki-qt-smoke.exe from inside it with Qt's bin dir stripped from PATH.
# Pass -SkipCargo / -SkipSmoke through: just package -SkipCargo
package *args:
    {{devshell}} & scripts/package.ps1 {{args}}

# Zip out/dist/anki-qt with a sha256, prove the archive round-trips and runs, then
# install it to %LOCALAPPDATA%\Programs\anki-qt (-Target / -SkipInstall pass through).
# Never builds: run 'just package' first.
install *args:
    & scripts/install.ps1 {{args}}
