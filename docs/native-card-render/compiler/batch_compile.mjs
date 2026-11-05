#!/usr/bin/env node
/**
 * Batch-compile a coverage set of real notetypes into Card IR fixtures.
 *
 * One shared media dir is reused across every bundle, so the ~50 MB of custom
 * fonts in this collection is decompressed once, not once per notetype.
 *
 * Usage:
 *   node batch_compile.mjs --collection <collection.anki21b> --colpkg <x.colpkg>
 *     [--names "Alias::Notetype,Other"] [--variants light@800x1]
 *     [--out-dir <dir>] [--work-dir <dir>] [--media-dir <dir>] [--only <alias>]
 *
 * Name syntax: "Alias::Notetype" pins the fixture filename; a bare notetype is
 * slugified. Aliases are what QA/WIN/AND should refer to.
 */
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import crypto from 'node:crypto';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { findWorkspaceRoot } from './workspace.mjs';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const DOCS = path.resolve(HERE, '..');
const ROOT = findWorkspaceRoot(HERE);
const PY = path.join(ROOT, 'anki-desktop', 'out', 'pyenv', 'Scripts', 'python.exe');
const DUMP = path.join(HERE, 'dump_bundle.py');
const COMPILE = path.join(HERE, 'compile_card.mjs');

// Weighted by real note counts in collection-20261105.colpkg (25,046 notes).
// These 10 cover ~96% of notes plus the structurally distinctive simple/cloze cases.
const DEFAULT_NAMES = [
  'JLPT-NEW::JLPT-NEW',
  'Kana-Basic::日语(假名到解释)-初级',
  'JlabNote::JlabNote-JlabConverted-1',
  'FuriganaV2K::Japanese (Furigana1, Kanji2 V2K)',
  'Core2kAnime::core2.3k-anime-card+',
  'Kaishi15k::Kaishi 1.5k',
  'Basic-ae247::Basic-ae247',
  'Cloze_Jap::Cloze Jap',
  'Basic::Basic',
  'ImageOcclusion::Image Occlusion',
];

function parseArgs(argv) {
  const o = {
    collection: null, colpkg: null, names: DEFAULT_NAMES,
    variants: 'light@800x1',
    outDir: path.join(DOCS, 'fixtures'),
    workDir: path.join(os.tmpdir(), 'anki-probe-20261105', 'batch'),
    mediaDir: null, only: null, screenshots: false,
  };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === '--collection') o.collection = argv[++i];
    else if (a === '--colpkg') o.colpkg = argv[++i];
    else if (a === '--names') o.names = argv[++i].split(',').map((x) => x.trim()).filter(Boolean);
    else if (a === '--variants') o.variants = argv[++i];
    else if (a === '--out-dir') o.outDir = argv[++i];
    else if (a === '--work-dir') o.workDir = argv[++i];
    else if (a === '--media-dir') o.mediaDir = argv[++i];
    else if (a === '--only') o.only = argv[++i];
    else if (a === '--screenshots') o.screenshots = true;
    else if (a === '--help') {
      console.log('see header of batch_compile.mjs');
      process.exit(0);
    }
  }
  if (!o.collection) throw new Error('--collection is required');
  if (!o.mediaDir) o.mediaDir = path.join(o.workDir, 'shared-media');
  return o;
}

const slug = (s) => s.replace(/[^\w.-]+/g, '_').replace(/^_+|_+$/g, '').slice(0, 48)
  || 'nt-' + crypto.createHash('sha1').update(s).digest('hex').slice(0, 6);

function tail(s, n = 1400) {
  const t = (s || '').trim();
  return t.length > n ? '...' + t.slice(-n) : t;
}

function jsonFrom(stdout) {
  const t = (stdout || '').trim();
  const i = t.indexOf('{');
  if (i < 0) return null;
  try { return JSON.parse(t.slice(i)); } catch { return null; }
}

function main() {
  const o = parseArgs(process.argv.slice(2));
  fs.mkdirSync(o.outDir, { recursive: true });
  fs.mkdirSync(o.workDir, { recursive: true });
  fs.mkdirSync(o.mediaDir, { recursive: true });

  const entries = o.names.map((raw) => {
    const [alias, notetype] = raw.includes('::')
      ? [raw.slice(0, raw.indexOf('::')), raw.slice(raw.indexOf('::') + 2)]
      : [slug(raw), raw];
    return { alias, notetype };
  }).filter((e) => !o.only || e.alias === o.only);

  const report = {
    generated_at: new Date().toISOString(),
    collection: o.collection,
    colpkg: o.colpkg,
    variants: o.variants,
    shared_media: o.mediaDir,
    total: entries.length,
    results: [],
  };

  for (const { alias, notetype } of entries) {
    const bundle = path.join(o.workDir, alias);
    const outPath = path.join(o.outDir, `${alias}.card.json`);
    const row = { alias, notetype, status: 'pending' };
    fs.mkdirSync(bundle, { recursive: true });

    const dumpArgs = [
      DUMP, '--collection', o.collection, '--out', bundle,
      '--notetype', notetype, '--variants', o.variants, '--media-dir', o.mediaDir,
    ];
    if (o.colpkg) dumpArgs.push('--colpkg', o.colpkg);
    const t0 = Date.now();
    const d = spawnSync(PY, dumpArgs, { encoding: 'utf8', maxBuffer: 32 * 1024 * 1024 });
    const dm = jsonFrom(d.stdout);
    if (d.status !== 0 || !dm) {
      // A notetype may exist with zero cards (e.g. Image Occlusion in this
      // collection). That is a coverage gap, not a compiler failure.
      const noCards = /not found/i.test((d.stderr || '') + (d.stdout || ''));
      row.status = noCards ? 'no_cards' : 'dump_failed';
      row.dump_stderr = tail(d.stderr);
      row.dump_stdout = tail(d.stdout, 500);
      report.results.push(row);
      console.log(`[${noCards ? 'NO CARDS' : 'FAIL dump '}] ${alias}: ${tail(d.stderr, 200)}`);
      continue;
    }
    row.bundle = {
      card_id: dm.card_id,
      question_bytes: dm.question_bytes,
      answer_bytes: dm.answer_bytes,
      css_bytes: dm.css_bytes,
      assets: dm.assets,
      unresolved_refs: dm.unresolved_refs,
    };

    const compileArgs = [COMPILE, '--bundle', bundle, '--out', outPath];
    if (o.screenshots) {
      // The Chromium shot is the QA baseline: it must be the same card, the
      // same variant and the same theme as the native rendering.
      compileArgs.push('--screenshots');
    }
    const c = spawnSync(process.execPath, compileArgs, {
      encoding: 'utf8', maxBuffer: 32 * 1024 * 1024, cwd: ROOT,
    });
    const cm = jsonFrom(c.stdout);
    if (c.status !== 0 || !cm) {
      row.status = 'compile_failed';
      row.compile_stderr = tail(c.stderr);
      row.compile_stdout = tail(c.stdout, 500);
      report.results.push(row);
      console.log(`[FAIL comp ] ${alias}: ${tail(c.stderr, 300)}`);
      continue;
    }
    row.status = cm.valid ? 'ok' : 'invalid';
    row.ir = outPath;
    row.bytes = cm.bytes;
    row.nodes = cm.nodes;
    row.assets = cm.assets;
    row.behaviors = cm.behaviors;
    row.trace = cm.trace;
    row.unsupported = cm.unsupported;
    row.errors = cm.errors;
    row.warnings = cm.warnings;
    row.elapsed_ms = Date.now() - t0;
    report.results.push(row);
    console.log(`[${row.status === 'ok' ? ' OK ' : 'WARN'}] ${alias.padEnd(16)} `
      + `q/a=${cm.nodes?.question?.[Object.keys(cm.nodes.question)[0]]?.nodes ?? '?'}`
      + `/${cm.nodes?.answer?.[Object.keys(cm.nodes.answer)[0]]?.nodes ?? '?'} `
      + `assets=${cm.assets} unsupported=${(cm.unsupported || []).length} `
      + `errors=${(cm.errors || []).length} ${row.elapsed_ms}ms`);
  }

  report.summary = {
    ok: report.results.filter((r) => r.status === 'ok').length,
    invalid: report.results.filter((r) => r.status === 'invalid').length,
    dump_failed: report.results.filter((r) => r.status === 'dump_failed').length,
    compile_failed: report.results.filter((r) => r.status === 'compile_failed').length,
    no_cards: report.results.filter((r) => r.status === 'no_cards').length,
  };
  const reportPath = path.join(o.outDir, 'coverage.json');
  fs.writeFileSync(reportPath, JSON.stringify(report, null, 2));
  console.log('\nSUMMARY', JSON.stringify(report.summary));
  console.log('REPORT', reportPath);
  if (report.summary.dump_failed + report.summary.compile_failed + report.summary.invalid > 0) {
    process.exitCode = 1;
  }
}

main();
