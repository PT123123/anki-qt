# native-layout — the Card IR layout kernel

Recomputes the layout of a Card IR at run time, so a card can be laid out at
any width or font size without asking the compiler for a new variant.

* **Crate**: `anki_native_layout` (Rust 2021, edition-independent workspace)
* **Layout engine**: [Taffy](https://github.com/DioxusLabs/taffy) 0.15 (MIT) —
  CSS Block + Flexbox + Grid
* **Standalone on purpose**: it does **not** join `backend/`'s Cargo workspace.
  `backend/` is a path dependency on `rslib`, and the root `AGENTS.md` forbids
  touching `rslib`, the DB schema, the sync protocol or the apkg format.

## Why it exists

The IR v0 freezes absolute rects measured by Chromium at compile time. That is
enough to *draw* a card, but not enough to *re-flow* one: a card that is 800 px
wide on the desktop has to be 360 px wide on a phone, and the runtime must be
able to re-flow it without a browser.

This crate is the v1 half of that story: it takes the same IR and lays it out
again with a real layout engine.

## What it does today

| Piece | Status |
|---|---|
| IR -> Taffy style translation (display / flex / grid / spacing / borders / alignment) | done |
| Block level layout reproduces the compile-time geometry | done (max drift 4.5 px on JLPT-NEW) |
| Text and image measurement from the IR itself | done |
| Host measurement callback (platform measures text with the real font) | done (C ABI) |
| Inline content (line boxes) | **not reproducible with IR v0** — see below |
| C ABI for the C++ / JNI side | done |

## The inline gap (measured, not guessed)

`ir_layout_report` groups the drift by node kind. On `JLPT-NEW` at the
compile-time width (800 px), question face:

```
question  light@800x1   nodes=33
  block   n=15  within= 6.7%  mean_pos=3.74  mean_size=0.15  max_pos=4.50  max_size=0.53
  inline  n=18  within= 0.0%  mean_pos=53.62 mean_size=123.90
```

Block level boxes reproduce the compile-time geometry (mean position drift of
3.7 px, max 4.5 px). Inline content does not, and the reason is in the IR,
not in the kernel:

* The IR stores an inline node's **final rect only**. It does not store the
  **line box** the node lives in, nor the inline node's own content box.
* Chromium's `getBoundingClientRect()` on an inline element returns the
  **union of its line boxes**, so an inline element that wraps across lines
  reports the full row width. `Basic`'s replay button reports `800 x 22`
  although the button itself is 22 px wide.
* The compiler also hoists inline SVG out of its parent and re-attaches it as
  a child, which can put the child's rect outside its parent's rect
  (`Basic` answer: the replay button's parent sits at y=1089 while the hoisted
  SVG reports y=307).

Taffy lays out a tree; a line box is not in the tree. So the kernel needs an IR
that carries line boxes before inline content can be re-flowed. That is an
**IR v1.1 compiler change** (`frame.rows[]` plus an inline content box), not a
kernel change.

The inline gap also propagates downwards: on the `JLPT-NEW` answer face the
block level drift grows to 45.6 px mean / 151 px max, because a line box that
is the wrong height shifts every block sibling below it.

## Building and testing

```powershell
just layout          # cargo build --release
just check-layout    # cargo test --release
just layout-report   # drift report for JLPT-NEW at 800 px
```

The gate in `tests/block_layout.rs` locks in the part the kernel owns: the
block level geometry of the real fixtures must stay within 8 px of the
compile-time rects.

## Using it from C++

```c
#include "ir_layout.h"

IrNodeRect rects[512];
size_t count = 0;
int status = ir_layout_compute(json, json_len, "question", "light@800x1",
                               800.0f, 1.0f, rects, 512, &count);
```

`ir_layout_compute_measured` takes a host callback instead, so the platform can
measure text with the font it will actually use:

```c
IrSize measure(void* ud, int64_t ir_id, int32_t node_type, const char* text,
               float avail_w, float avail_h);
```

The crate ships a `cdylib`; the header is generated from the `#[repr(C)]`
types in `src/lib.rs`.

## Using it from Rust

```rust
let card = anki_native_layout::parse_card(&json)?;
let result = anki_native_layout::layout(&card, "question", Some("light@800x1"), 800.0, None)?;
for rect in &result.rects {
    println!("node {} at {:.1},{:.1} {:.1}x{:.1}", rect.ir_id, rect.x, rect.y, rect.w, rect.h);
}
```
