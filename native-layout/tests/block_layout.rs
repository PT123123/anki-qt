//! Locks in what the layout kernel is actually good at.
//!
//! The Card IR v0 stores absolute rects measured by Chromium, but it does not
//! store the line box structure of inline content: an inline node only has
//! its final rect. Taffy cannot reproduce a line box from that, so inline
//! nodes are expected to drift once the kernel re-flows them.
//!
//! Block level layout, on the other hand, must reproduce the compile-time
//! geometry almost exactly — that is the part the kernel owns.

use std::path::PathBuf;

use anki_native_layout::ir::flatten;
use anki_native_layout::{layout, parse_card};

fn fixture(name: &str) -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("..")
        .join("docs")
        .join("native-card-render")
        .join("fixtures")
        .join(name)
}

/// The `display` value the compiler resolved for a node.
fn display_of(node: &anki_native_layout::Node) -> &str {
    node.style.get("display").map(String::as_str).unwrap_or("")
}

fn is_block_level(node: &anki_native_layout::Node) -> bool {
    // A text node carries no style of its own, so its `display` would be
    // inherited from the parent box. In CSS a text run is inline content, and
    // the IR gives it no line box structure either, so it belongs to the
    // group the kernel cannot reproduce.
    if node.node_type == "text" {
        return false;
    }
    match display_of(node) {
        "inline" | "inline-block" | "inline-flex" | "inline-grid" | "none" => false,
        _ => true,
    }
}

struct BlockDelta {
    max_position: f32,
    max_size: f32,
    count: usize,
}

fn block_deltas(fixture_name: &str, side: &str, variant: &str) -> BlockDelta {
    let bytes = std::fs::read(fixture(fixture_name)).expect("fixture readable");
    let card = parse_card(&bytes).expect("fixture parses");
    let result = layout(&card, side, Some(variant), 800.0, None).expect("layout runs");
    let frame = card
        .sides
        .get(side)
        .and_then(|variants| variants.get(variant))
        .expect("frame exists");

    let computed: std::collections::HashMap<i64, (f32, f32, f32, f32)> = result
        .rects
        .iter()
        .map(|r| (r.ir_id, (r.x, r.y, r.w, r.h)))
        .collect();

    let mut worst_position = 0.0f32;
    let mut worst_size = 0.0f32;
    let mut count = 0usize;
    for node in flatten(&frame.root) {
        if !is_block_level(node) {
            continue;
        }
        let Some(&(x, y, w, h)) = computed.get(&node.id) else {
            continue;
        };
        count += 1;
        worst_position = worst_position.max((x - node.rect.x).abs()).max((y - node.rect.y).abs());
        worst_size = worst_size.max((w - node.rect.w).abs()).max((h - node.rect.h).abs());
    }
    BlockDelta {
        max_position: worst_position,
        max_size: worst_size,
        count,
    }
}

#[test]
fn block_level_layout_reproduces_the_compile_time_geometry() {
    // JLPT-NEW is the heaviest template in the set: nested flex rows, ruby
    // annotations, an audio button and a wide content column.
    let delta = block_deltas("JLPT-NEW.card.json", "question", "light@800x1");
    assert!(delta.count >= 10, "expected block nodes, got {}", delta.count);
    assert!(
        delta.max_position <= 8.0,
        "block positions drifted by {}px",
        delta.max_position
    );
    assert!(
        delta.max_size <= 8.0,
        "block sizes drifted by {}px",
        delta.max_size
    );
}

#[test]
fn block_level_layout_holds_for_the_simple_template() {
    let delta = block_deltas("Kana-Basic.card.json", "question", "light@800x1");
    assert!(delta.count >= 3, "expected block nodes, got {}", delta.count);
    assert!(
        delta.max_position <= 8.0,
        "block positions drifted by {}px",
        delta.max_position
    );
    assert!(
        delta.max_size <= 8.0,
        "block sizes drifted by {}px",
        delta.max_size
    );
}

#[test]
fn every_fixture_parses_and_lays_out() {
    let dir = PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("..")
        .join("docs")
        .join("native-card-render")
        .join("fixtures");
    let mut checked = 0;
    for entry in std::fs::read_dir(dir).expect("fixture dir") {
        let path = entry.expect("dir entry").path();
        if path.extension().and_then(|e| e.to_str()) != Some("json") {
            continue;
        }
        if path.file_name().and_then(|n| n.to_str()) == Some("coverage.json") {
            continue;
        }
        let bytes = std::fs::read(&path).expect("readable");
        let card = parse_card(&bytes).expect("parses");
        for side in card.sides.keys() {
            let variants: Vec<String> = card.sides[side].keys().cloned().collect();
            for variant in variants {
                let result = layout(&card, side, Some(&variant), 800.0, None)
                    .unwrap_or_else(|e| panic!("{} {side}/{variant}: {e}", path.display()));
                assert!(
                    !result.rects.is_empty(),
                    "{} {side}/{variant}: no rects",
                    path.display()
                );
            }
        }
        checked += 1;
    }
    assert!(checked >= 9, "expected the 9 template fixtures, got {checked}");
}
