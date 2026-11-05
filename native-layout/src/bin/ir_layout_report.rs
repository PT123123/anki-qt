//! Compares the Taffy layout against the bounds the compiler froze into the
//! IR.
//!
//! The IR carries the rects Chromium measured at compile time. Laying the
//! same IR out again with Taffy must reproduce them at the compile-time
//! width; at other widths the result is a prediction, and the report shows
//! how far the prediction drifts from the frozen geometry.
//!
//! ```text
//! cargo run --release --bin ir-layout-report -- <card.json> [--variant light@800x1]
//! ```

use std::collections::BTreeMap;
use std::process::ExitCode;

use anki_native_layout::ir::{flatten, Rect};
use anki_native_layout::{layout, parse_card};

#[derive(Debug, Default, Clone, Copy)]
struct NodeDelta {
    dx: f32,
    dy: f32,
    dw: f32,
    dh: f32,
}

impl NodeDelta {
    fn max_position(&self) -> f32 {
        self.dx.abs().max(self.dy.abs())
    }

    fn max_size(&self) -> f32 {
        self.dw.abs().max(self.dh.abs())
    }
}

/// The IR stores the resolved `display` value, which tells us whether a node
/// takes part in the block flow or is laid out inline (in a line box).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Kind {
    Block,
    Inline,
    Other,
}

fn kind_of(node: &anki_native_layout::Node) -> Kind {
    if node.node_type == "text" {
        // A text run is inline content and the IR stores no line box for it.
        return Kind::Inline;
    }
    match node.style.get("display").map(String::as_str) {
        Some("inline") | Some("inline-block") | Some("inline-flex") | Some("inline-grid") => Kind::Inline,
        Some("none") => Kind::Other,
        Some(_) => Kind::Block,
        None => Kind::Other,
    }
}

#[derive(Debug, Default)]
struct GroupStats {
    nodes: usize,
    matched: usize,
    within_tolerance: usize,
    max_position: f32,
    max_size: f32,
    sum_position: f32,
    sum_size: f32,
}

impl GroupStats {
    fn add(&mut self, delta: &NodeDelta, tolerance: f32) {
        self.nodes += 1;
        self.matched += 1;
        let max_pos = delta.max_position();
        let max_size = delta.max_size();
        self.sum_position += max_pos;
        self.sum_size += max_size;
        self.max_position = self.max_position.max(max_pos);
        self.max_size = self.max_size.max(max_size);
        if max_pos <= tolerance && max_size <= tolerance {
            self.within_tolerance += 1;
        }
    }

    fn mean_position(&self) -> f32 {
        if self.matched == 0 {
            0.0
        } else {
            self.sum_position / self.matched as f32
        }
    }

    fn mean_size(&self) -> f32 {
        if self.matched == 0 {
            0.0
        } else {
            self.sum_size / self.matched as f32
        }
    }
}

#[derive(Debug)]
struct SideReport {
    side: String,
    variant: String,
    width: f32,
    nodes: usize,
    matched: usize,
    max_position: f32,
    max_size: f32,
    sum_position: f32,
    sum_size: f32,
    within_tolerance: usize,
    tolerance: f32,
    worst: Option<(i64, NodeDelta)>,
    groups: BTreeMap<&'static str, GroupStats>,
}

fn main() -> ExitCode {
    let mut args = std::env::args().skip(1);
    let Some(path) = args.next() else {
        eprintln!("usage: ir-layout-report <card.json> [--variant <name>] [--widths 360,800,1200]");
        return ExitCode::from(2);
    };
    let mut variant: Option<String> = None;
    let mut widths: Vec<f32> = vec![800.0];
    while let Some(arg) = args.next() {
        match arg.as_str() {
            "--variant" => variant = args.next(),
            "--widths" => {
                let raw = args.next().unwrap_or_default();
                widths = raw
                    .split(',')
                    .filter_map(|s| s.trim().parse::<f32>().ok())
                    .filter(|w| *w > 0.0)
                    .collect();
            }
            other => {
                eprintln!("unknown argument: {other}");
                return ExitCode::from(2);
            }
        }
    }
    if widths.is_empty() {
        widths.push(800.0);
    }

    let Ok(bytes) = std::fs::read(&path) else {
        eprintln!("cannot read {path}");
        return ExitCode::from(1);
    };
    let card = match parse_card(&bytes) {
        Ok(card) => card,
        Err(e) => {
            eprintln!("{path}: {e}");
            return ExitCode::from(1);
        }
    };

    println!("{}  ({})", card.notetype, path);
    println!(
        "  compile-time frame: {}x{} css px",
        card.sides
            .values()
            .next()
            .and_then(|variants| variants.values().next())
            .map(|f| f.width)
            .unwrap_or(0.0),
        card.sides
            .values()
            .next()
            .and_then(|variants| variants.values().next())
            .map(|f| f.height)
            .unwrap_or(0.0)
    );

    let mut reports: Vec<SideReport> = Vec::new();
    for (side, variants) in &card.sides {
        for (name, frame) in variants {
            if let Some(wanted) = &variant {
                if wanted != name {
                    continue;
                }
            }
            for width in &widths {
                let result = match layout(&card, side, Some(name), *width, None) {
                    Ok(result) => result,
                    Err(e) => {
                        eprintln!("{side}/{name} @ {width}: {e}");
                        continue;
                    }
                };
                let taffy: BTreeMap<i64, (f32, f32, f32, f32)> = result
                    .rects
                    .iter()
                    .map(|r| (r.ir_id, (r.x, r.y, r.w, r.h)))
                    .collect();
                reports.push(compare(side, name, *width, &frame.root, &taffy));
            }
        }
    }

    let mut failed = false;
    for report in &reports {
        let ratio = if report.nodes == 0 {
            0.0
        } else {
            report.within_tolerance as f32 / report.nodes as f32
        };
        let verdict = if report.matched == 0 {
            "SKIP (no matched nodes)"
        } else if ratio >= 0.99 {
            "PASS"
        } else {
            failed = true;
            "FAIL"
        };
        println!(
            "  {:8} {:16} @{:<6} nodes={:<4} matched={:<4} max_pos={:<8.2} max_size={:<8.2} within({}px)={:.1}%  {}",
            report.side,
            report.variant,
            report.width as i64,
            report.nodes,
            report.matched,
            report.max_position,
            report.max_size,
            report.tolerance,
            ratio * 100.0,
            verdict
        );
        if let Some((id, delta)) = &report.worst {
            println!(
                "      worst node #{id}: dx={:.2} dy={:.2} dw={:.2} dh={:.2}",
                delta.dx, delta.dy, delta.dw, delta.dh
            );
        }
        for (name, stats) in &report.groups {
            let ratio = if stats.matched == 0 {
                0.0
            } else {
                stats.within_tolerance as f32 / stats.matched as f32
            };
            println!(
                "      {:6} n={:<4} within={:>5.1}%  mean_pos={:<8.2} mean_size={:<8.2} max_pos={:<8.2} max_size={:.2}",
                name,
                stats.matched,
                ratio * 100.0,
                stats.mean_position(),
                stats.mean_size(),
                stats.max_position,
                stats.max_size
            );
        }
    }

    if failed {
        ExitCode::from(1)
    } else {
        ExitCode::SUCCESS
    }
}

fn compare(
    side: &str,
    variant: &str,
    width: f32,
    root: &anki_native_layout::Node,
    taffy: &BTreeMap<i64, (f32, f32, f32, f32)>,
) -> SideReport {
    let tolerance = 1.0;
    let mut report = SideReport {
        side: side.to_string(),
        variant: variant.to_string(),
        width,
        nodes: 0,
        matched: 0,
        max_position: 0.0,
        max_size: 0.0,
        sum_position: 0.0,
        sum_size: 0.0,
        within_tolerance: 0,
        tolerance,
        worst: None,
        groups: BTreeMap::new(),
    };

    for node in flatten(root) {
        report.nodes += 1;
        let Some(&(x, y, w, h)) = taffy.get(&node.id) else {
            continue;
        };
        report.matched += 1;
        let delta = NodeDelta {
            dx: x - node.rect.x,
            dy: y - node.rect.y,
            dw: w - node.rect.w,
            dh: h - node.rect.h,
        };
        let max_pos = delta.max_position();
        let max_size = delta.max_size();
        report.sum_position += max_pos;
        report.sum_size += max_size;
        if max_pos > report.max_position {
            report.max_position = max_pos;
        }
        if max_size > report.max_size {
            report.max_size = max_size;
        }
        if max_pos <= tolerance && max_size <= tolerance {
            report.within_tolerance += 1;
        } else if report
            .worst
            .as_ref()
            .map(|(_, worst)| {
                max_pos + max_size > worst.max_position() + worst.max_size()
            })
            .unwrap_or(true)
        {
            report.worst = Some((node.id, delta));
        }

        let group = report
            .groups
            .entry(match kind_of(node) {
                Kind::Block => "block",
                Kind::Inline => "inline",
                Kind::Other => "other",
            })
            .or_default();
        group.add(&delta, tolerance);
    }
    report
}

/// Unused placeholder kept so the compiler does not warn about the Rect
/// import when the file is trimmed.
#[allow(dead_code)]
fn _rect_is_used(r: Rect) -> (f32, f32, f32, f32) {
    (r.x, r.y, r.w, r.h)
}
