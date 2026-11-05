#!/usr/bin/env node
/**
 * Card IR validator — no third-party dependency (no ajv in this workspace).
 *
 * Checks structural conformance to schema/card_ir.schema.json AND the purity
 * contract: the IR must not contain anything that still needs a browser at
 * runtime (HTML tags, CSS selectors, var()/calc()/url(), JS handlers).
 *
 * Usage: node validate.mjs <ir.json> [--strict]
 * Exports: validate(ir) -> { ok, errors, warnings }
 */

import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const VERSION = '0.1.0';
const NODE_TYPES = new Set(['text', 'box', 'image', 'svg', 'ruby', 'audio', 'cloze', 'break', 'input']);
const BEHAVIORS = new Set([
  'play-audio', 'replay-audio', 'reveal-cloze', 'toggle', 'show-panel',
  'open-link', 'host-command', 'check-answer',
]);
const HEX64 = /^[0-9a-f]{64}$/;
const VARIANT = /^(light|dark)@\d+x[\d.]+$/;

// Anything matching these means we leaked HTML/CSS/JS into the runtime payload.
const IMPURITY = [
  [/<script/i, '<script'],
  [/<style/i, '<style'],
  [/<!doctype/i, '<!doctype'],
  [/<div\b/i, '<div'],
  [/url\s*\(/i, 'url('],
  [/var\s*\(/i, 'var('],
  [/calc\s*\(/i, 'calc('],
  [/:hover\b/i, ':hover selector'],
  [/#qa\b/i, '#qa selector'],
  [/\.card\d?\b/i, '.card selector'],
  [/onclick\s*=/i, 'inline JS handler'],
  [/javascript:/i, 'javascript: URL'],
  [/\[\[type:/i, 'typed-answer host marker'],
  [/\[sound:/i, 'sound host marker'],
  [/\[anki:tts/i, 'tts host marker'],
];

export function validate(ir) {
  const errors = [];
  const warnings = [];
  const fail = (msg) => errors.push(msg);

  if (!ir || typeof ir !== 'object') return { ok: false, errors: ['IR is not an object'], warnings };
  if (ir.ir_version !== VERSION) fail(`ir_version must be ${VERSION}, got ${ir.ir_version}`);
  for (const k of ['card_id', 'notetype', 'source', 'assets', 'variants', 'sides']) {
    if (ir[k] === undefined) fail(`missing required field: ${k}`);
  }
  if (!Array.isArray(ir.variants) || !ir.variants.length) fail('variants must be a non-empty array');
  for (const v of ir.variants || []) if (!VARIANT.test(v)) fail(`bad variant key: ${v}`);

  const src = ir.source || {};
  for (const k of ['template_sha256', 'css_sha256', 'compiler', 'chromium', 'compiled_at']) {
    if (!src[k]) fail(`source.${k} missing`);
  }
  if (src.template_sha256 && !HEX64.test(src.template_sha256)) fail('source.template_sha256 is not sha256');
  if (src.css_sha256 && !HEX64.test(src.css_sha256)) fail('source.css_sha256 is not sha256');

  for (const [i, a] of (ir.assets || []).entries()) {
    if (!a.name || !HEX64.test(a.sha256 || '')) fail(`assets[${i}].sha256 is not sha256`);
    if (!Number.isInteger(a.bytes) || a.bytes < 0) fail(`assets[${i}].bytes invalid`);
  }
  for (const b of ir.behaviors || []) {
    if (!BEHAVIORS.has(b.kind)) fail(`unknown behavior kind: ${b.kind}`);
  }

  let totalNodes = 0;
  const walk = (node, where) => {
    if (!node || typeof node !== 'object') { fail(`${where}: node is not an object`); return; }
    totalNodes++;
    if (!Number.isInteger(node.id)) fail(`${where}: missing numeric id`);
    if (!NODE_TYPES.has(node.type)) fail(`${where}: unknown node type ${node.type}`);
    if (!node.style || typeof node.style !== 'object') fail(`${where}: missing style object`);
    if (!node.rect || ['x', 'y', 'w', 'h'].some((k) => !Number.isFinite(node.rect[k]))) {
      fail(`${where}: invalid rect`);
    }
    for (const [k, v] of Object.entries(node.style || {})) {
      if (typeof v === 'string' && /(var\(|calc\(|url\(|attr\()/i.test(v)) {
        fail(`${where}: unresolved CSS in style.${k}: ${v.slice(0, 60)}`);
      }
    }
    if (!Array.isArray(node.children)) fail(`${where}: children must be an array`);
    for (const [i, c] of (node.children || []).entries()) walk(c, `${where}/children[${i}]`);
  };

  for (const side of ['question', 'answer']) {
    const frames = ir.sides?.[side];
    if (!frames || typeof frames !== 'object') { fail(`sides.${side} missing`); continue; }
    for (const v of ir.variants || []) {
      const f = frames[v];
      if (!f) { fail(`sides.${side}.${v} missing`); continue; }
      if (!Number.isFinite(f.width) || !Number.isFinite(f.height)) fail(`sides.${side}.${v}: bad width/height`);
      if (!Number.isInteger(f.node_count)) fail(`sides.${side}.${v}: node_count missing`);
      walk(f.root, `sides.${side}.${v}.root`);
    }
  }

  const blob = JSON.stringify(ir);
  for (const [re, label] of IMPURITY) {
    if (re.test(blob)) fail(`IR purity violation: ${label} present`);
  }
  if (ir.unsupported?.length) {
    fail(`unsupported JS intents present (should fall back to WebView): ${ir.unsupported.join(', ')}`);
  }
  for (const w of ir.warnings || []) warnings.push(w);
  if (!totalNodes) fail('IR has no nodes');

  return { ok: errors.length === 0, errors, warnings, node_count: totalNodes };
}

const isCli = process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href;
if (isCli) {
  const file = process.argv[2];
  if (!file) {
    console.log('usage: node validate.mjs <ir.json>');
    process.exit(2);
  }
  const ir = JSON.parse(fs.readFileSync(path.resolve(file), 'utf8'));
  const r = validate(ir);
  console.log(JSON.stringify(r, null, 2));
  if (!r.ok) process.exit(1);
}
