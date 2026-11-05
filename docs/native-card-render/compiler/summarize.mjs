#!/usr/bin/env node
/**
 * Coverage-set dashboard: validate every fixture and report the frozen IR
 * semantics that WIN / AND / QA have to implement.
 *
 * Usage: node summarize.mjs [--fixtures <dir>]
 * Exits non-zero if any fixture fails validate() purity/structure checks.
 */
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { validate } from './validate.mjs';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const FIX = process.argv.includes('--fixtures')
  ? path.resolve(process.argv[process.argv.indexOf('--fixtures') + 1])
  : path.join(HERE, '..', 'fixtures');

// Measured 2026-11-05 on work/import-src/collection-20261105.colpkg
// (25,046 notes / 29,639 cards). Only used for weighted coverage reporting.
const NOTE_COUNTS = {
  'JLPT-NEW': 12810,
  'Kana-Basic': 2082,
  'JlabNote': 2074,
  'FuriganaV2K': 1987,
  'Core2kAnime': 1972,
  'Kaishi15k': 1500,
  'Basic-ae247': 500,
  'Cloze_Jap': 227,
  'Basic': 73,
  'ImageOcclusion': 0,
};
const TOTAL_NOTES = 25046;

const walk = (n, out = []) => {
  out.push(n);
  for (const c of n.children || []) walk(c, out);
  return out;
};

const files = fs.readdirSync(FIX).filter((f) => f.endsWith('.card.json')).sort();
const rows = [];
let allValid = true;
let totalBytes = 0;

for (const f of files) {
  const p = path.join(FIX, f);
  const ir = JSON.parse(fs.readFileSync(p, 'utf8'));
  const v = validate(ir);
  if (!v.ok) allValid = false;
  const alias = f.replace(/\.card\.json$/, '');
  const types = new Map();
  const actions = new Map();
  let hoverGroups = 0;
  let hoverChangedNodes = 0;
  let hoverRules = 0;
  let hoverTriggers = 0;
  let nodes = 0;
  for (const side of ['question', 'answer']) {
    for (const frame of Object.values(ir.sides[side] || {})) {
      const ns = walk(frame.root);
      nodes += ns.length;
      for (const n of ns) {
        types.set(n.type, (types.get(n.type) || 0) + 1);
        for (const a of n.actions || []) actions.set(a.kind, (actions.get(a.kind) || 0) + 1);
      }
      const hd = frame.hover_deltas || {};
      hoverGroups += Object.keys(hd).length;
      hoverRules += frame.hover_rule_count || 0;
      hoverTriggers += frame.hover_trigger_count || 0;
      for (const byNode of Object.values(hd)) hoverChangedNodes += Object.keys(byNode).length;
    }
  }
  const behaviors = new Map();
  for (const b of ir.behaviors || []) behaviors.set(b.kind, (behaviors.get(b.kind) || 0) + 1);
  const bytes = fs.statSync(p).size;
  totalBytes += bytes;
  rows.push({
    alias, valid: v.ok, errors: v.errors.length,
    variants: ir.variants.length, nodes, bytes,
    bytes_kb: +(bytes / 1024).toFixed(1),
    types: [...types.entries()].sort((a, b) => b[1] - a[1]).map(([k, n]) => `${k}:${n}`).join(' '),
    actions: [...actions.entries()].map(([k, n]) => `${k}:${n}`).join(' ') || '-',
    behaviors: [...behaviors.entries()].map(([k, n]) => `${k}:${n}`).join(' ') || '-',
    hover_groups: hoverGroups, hover_changed_nodes: hoverChangedNodes,
    hover_rules: hoverRules, hover_triggers: hoverTriggers,
    warnings: (ir.warnings || []).length,
    unsupported: (ir.unsupported || []).length,
    notes: NOTE_COUNTS[alias] ?? 0,
  });
}

console.log('=== Card IR fixtures:', FIX, '===');
console.log('files=%d  total=%d KB  all_valid=%s', files.length, Math.round(totalBytes / 1024), allValid);
for (const r of rows) {
  console.log(
    `\n[${r.valid ? 'OK' : 'BAD'}] ${r.alias.padEnd(16)} notes=${String(r.notes).padStart(6)} `
    + `variants=${r.variants} nodes=${r.nodes} ${r.bytes_kb}KB warn=${r.warnings} unsupported=${r.unsupported}`
  );
  console.log('  types    ', r.types);
  console.log('  actions  ', r.actions);
  console.log('  behaviors', r.behaviors);
  console.log('  hover    ', `css_rules=${r.hover_rules} live_triggers=${r.hover_triggers} groups=${r.hover_groups} changed_nodes=${r.hover_changed_nodes}`);
  if (r.errors) console.log('  ERRORS   ', r.errors);
}

const covered = rows.filter((r) => r.valid).reduce((n, r) => n + r.notes, 0);
console.log('\n=== WEIGHTED COVERAGE ===');
console.log(`compiled notetypes cover ${covered} / ${TOTAL_NOTES} notes = ${(100 * covered / TOTAL_NOTES).toFixed(1)}%`);

const cov = path.join(FIX, 'coverage.json');
if (fs.existsSync(cov)) {
  const c = JSON.parse(fs.readFileSync(cov, 'utf8'));
  console.log('batch summary:', JSON.stringify(c.summary), 'variants:', c.variants);
  for (const r of c.results) {
    if (r.status === 'no_cards') console.log(`  no_cards: ${r.alias} (${r.notetype}) — notetype exists but has zero cards in this collection`);
  }
}
if (!allValid) process.exit(1);
