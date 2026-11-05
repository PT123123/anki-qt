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

# Compile the Qt shell and the four test binaries
compile:
    {{devshell}} cmake --build {{BUILD}}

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

# Everything, including the windowed card gate
check-all:
    {{devshell}} ctest --test-dir {{BUILD}} --output-on-failure

# Everything that can fail offline
verify: probe compile check check-backend check-card check-e2e

# Launch the built app only; never falls back to building
run:
    $env:PATH = "{{QT}}/bin;" + $env:PATH; & "{{BUILD}}/anki-qt.exe"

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
