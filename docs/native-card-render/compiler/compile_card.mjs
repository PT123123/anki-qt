#!/usr/bin/env node
/**
 * RenderBundle -> Card IR (A2 offline pre-compilation).
 *
 * This is the ONLY place a browser appears in the whole system. It runs once
 * per card/template at import time, freezes template JS + CSS into concrete
 * values, and emits a static view tree. The reviewer never sees HTML/CSS/JS.
 *
 * Usage:
 *   node compile_card.mjs --bundle <bundle-dir> [--out <ir.json>]
 *                         [--variants light@800x1,dark@800x1] [--screenshots]
 *
 * Requires: anki-desktop/node_modules/playwright + ms-playwright chromium
 * (already present in this workspace; do not install anything).
 */

import fs from 'node:fs';
import path from 'node:path';
import http from 'node:http';
import crypto from 'node:crypto';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { createRequire } from 'node:module';
import { validate } from './validate.mjs';
import { findWorkspaceRoot } from './workspace.mjs';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const ROOT = findWorkspaceRoot(HERE);
const ANKI_DESKTOP = path.join(ROOT, 'anki-desktop');
const HOST_STUBS = path.join(HERE, 'host_stubs.js');
const SCHEMA_VERSION = '0.1.0';

const require = createRequire(path.join(ANKI_DESKTOP, 'package.json'));
const { chromium } = require('playwright');

const MIME = {
  '.css': 'text/css; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.html': 'text/html; charset=utf-8',
  '.svg': 'image/svg+xml',
  '.png': 'image/png', '.jpg': 'image/jpeg', '.jpeg': 'image/jpeg',
  '.webp': 'image/webp', '.gif': 'image/gif',
  '.woff': 'font/woff', '.woff2': 'font/woff2',
  '.otf': 'font/otf', '.ttf': 'font/ttf',
  '.mp3': 'audio/mpeg', '.ogg': 'audio/ogg', '.wav': 'audio/wav',
};

const sha256 = (buf) => crypto.createHash('sha256').update(buf).digest('hex');

// File-system safe name for a notetype: the batch compiler writes one
// screenshot folder per template, and notetypes may contain spaces, CJK and
// slashes. A name that carries no alphanumeric character at all (a pure CJK
// notetype, say) falls back to a hash so the folder stays predictable.
// The QA gate reimplements this rule; keep both in sync.
const slug = (s) => {
  const cleaned = s.replace(/[^\w.-]+/g, '_').replace(/^_+|_+$/g, '').slice(0, 48);
  if (/[A-Za-z0-9]/.test(cleaned)) {
    return cleaned;
  }
  return 'nt-' + sha256(Buffer.from(s)).slice(0, 6);
};

function parseArgs(argv) {
  const out = { variants: null, screenshots: false, bundle: null, out: null };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === '--bundle') out.bundle = argv[++i];
    else if (a === '--out') out.out = argv[++i];
    else if (a === '--variants') out.variants = argv[++i];
    else if (a === '--screenshots') out.screenshots = true;
    else if (a === '--help') { out.help = true; }
  }
  if (!out.bundle || out.help) {
    console.log('usage: node compile_card.mjs --bundle <dir> [--out <ir.json>] [--variants a,b] [--screenshots]');
    process.exit(out.help ? 0 : 2);
  }
  return out;
}

function parseVariant(v) {
  const m = /^(light|dark)@(\d+)x([\d.]+)$/.exec(v);
  if (!m) throw new Error(`bad variant: ${v} (expected light|dark@<width>x<scale>)`);
  return { key: v, theme: m[1], width: Number(m[2]), scale: Number(m[3]) };
}

/** Expand host markers that a real reviewer replaces before showing the card.
 *  `[sound:x.mp3]` / `[anki:tts...]` are NOT HTML: Chromium would render them as
 *  literal text. Anki's reviewer turns them into a play button, so the compiler
 *  must do the same or the IR loses audio entirely (98.2% of notes in the
 *  measured collection carry a sound marker).
 */
function expandHostMarkers(fragment) {
  const esc = (s) => s.replace(/&/g, '&amp;').replace(/"/g, '&quot;')
    .replace(/</g, '&lt;').replace(/>/g, '&gt;');
  // Real Anki rewrites a [sound:] marker into this markup (qt/aqt/sound.py):
  // an <a class="replay-button soundLink"> holding an inline playImage SVG.
  // Reproducing it verbatim matters for two reasons: the template's own CSS
  // (.replay-button svg { width: var(--audio-button-size) }) then styles the
  // button exactly as it does in the reviewer, and the native renderer can
  // reuse the very same SVG instead of inventing its own glyph.
  const playButton = (marker) =>
    `<a class="replay-button soundLink" href="#" draggable="false" ${marker}>` +
    `<svg class="playImage" viewBox="0 0 64 64" version="1.1">` +
    `<circle cx="32" cy="32" r="29"></circle>` +
    `<path d="M56.502,32.301l-37.502,20.101l0.329,-40.804l37.173,20.703Z"></path>` +
    `</svg></a>`;
  return fragment
    .replace(/\[sound:([^\]]+)\]/g, (_m, name) => playButton(`data-ir-audio="${esc(name)}"`))
    .replace(/\[anki:tts([^\]]*)\]/g, (_m, rest) =>
      `<span class="ir-audio ir-tts" data-ir-tts="${esc(rest)}"></span>`)
    // {{type:...}} renders to [[type:<spec>]] in rslib output. A browser shows
    // it as literal text; the reviewer replaces it with an answer input box.
    .replace(/\[\[type:([^\]]+)\]\]/g, (_m, spec) =>
      `<span class="ir-input" data-ir-type="${esc(spec)}"></span>`);
}

function harness({ side, variant, fragment, cssName }) {
  // The template's theme variables live on `:root.night-mode` (hyphenated).
  // Measured in Chromium: `night_mode` / `nightMode` on <html> do NOT switch
  // the theme, because a later plain `:root` block wins on equal specificity.
  // `night-mode` does. The other class names are kept because templates also
  // match `:root .night_mode` (a descendant) and `.card.nightMode`.
  const night = variant.theme === 'dark' ? ' night-mode night_mode nightMode' : '';
  const cls = side === 'answer' ? 'card card2' : 'card card1';
  // The theme class belongs on <html>, not <body>: the templates define their
  // custom properties on `:root` (which is <html>), so `:root.night-mode`
  // never matched when the class sat on <body> and every var() fell back to
  // its initial value. Real Anki sets it on the document element too.
  return `<!doctype html>
<html lang="ja" class="${night.trim()}"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<link rel="stylesheet" href="/${cssName}">
<style>
  html { font-size: ${16 * variant.scale}px; }
  html, body { margin: 0; padding: 0; }
  #quiz, #qa { display: block; }
  /* The play button is Anki's own markup; the template sizes it through
     --audio-button-size, so it must not be forced to a fixed box here.
     Only the TTS placeholder (no real Anki counterpart) gets a box. */
  .ir-audio { vertical-align: middle; }
  .ir-tts { display: inline-block; width: 1.2em; height: 1.2em; vertical-align: middle; }
  .ir-input { display: inline-block; box-sizing: border-box; width: 12em; height: 1.6em;
              border: 1px solid #888; vertical-align: middle; }
</style>
</head>
<body class="${cls}">
<div id="quiz"><div id="qa">${expandHostMarkers(fragment)}</div></div>
</body></html>`;
}

/** Runs inside Chromium: freeze the live DOM into plain data. */
function serializeDom() {
  // Collect the element that TRIGGERS each hover rule (the selector part before
  // :hover). A touch device has no hover, so these become tap-triggered
  // show-panel actions; the style delta is sampled below by the Node side.
  const hoverGroups = [];
  let hoverRuleCount = 0;
  try {
    const seen = new Set();
    for (const sheet of document.styleSheets) {
      let rules;
      try { rules = sheet.cssRules; } catch { continue; }
      const expand = (sel, parent) => (parent && sel.includes('&')
        ? sel.replace(/&/g, parent) : sel);
      const addTriggers = (st) => {
        if (!st || !/:hover/i.test(st)) return;
        hoverRuleCount += 1;
        for (const part of st.split(',')) {
          const m = /^(.*?):hover/i.exec(part.trim());
          const trig = m ? m[1].trim() : '';
          // :not()/:has() pseudo-arguments cannot be reduced to a trigger.
          if (!trig || trig.includes('(') || seen.has(trig)) continue;
          let hit = null;
          try { hit = document.querySelector(trig); } catch { continue; }
          if (!hit) continue; // only triggers that actually exist on this side
          seen.add(trig);
          hoverGroups.push({ group: 'h' + hoverGroups.length, selector: trig });
        }
      };
      const scan = (list, parent) => {
        for (const r of list) {
          // @import lives behind CSSImportRule.styleSheet, not cssRules.
          if (r.styleSheet) {
            try { scan(r.styleSheet.cssRules, parent); } catch { /* opaque */ }
            continue;
          }
          const st = expand(r.selectorText || '', parent);
          addTriggers(st);
          // Chromium gives EVERY CSSStyleRule a (usually empty) cssRules list,
          // so the length check is essential; otherwise no selector is ever read.
          if (r.cssRules && r.cssRules.length) {
            try { scan(r.cssRules, expand(r.selectorText || parent || '', parent)); } catch { /* opaque */ }
          }
        }
      };
      scan(rules, '');
    }
  } catch { /* stylesheet access denied: no hover behaviour emitted */ }

  const HOST_COMMANDS = {
    feedback: 'feedback',
    lookup: 'lookup',
    toggle_jp1k_furigana: 'toggle-furigana',
    toggle_furigana: 'toggle-furigana',
    leftdisplay: 'show-left',
    rightdisplay: 'show-right',
    playvideo: 'play-video',
  };

  const PROPS = [
    'display', 'position', 'box-sizing', 'visibility', 'opacity',
    'overflow', 'overflow-x', 'overflow-y', 'float', 'clear', 'z-index',
    'color', 'background-color', 'background-image', 'background-size',
    'background-position', 'background-repeat',
    'font-family', 'font-size', 'font-weight', 'font-style', 'font-variant',
    'line-height', 'letter-spacing', 'word-spacing', 'text-align',
    'text-decoration-line', 'text-decoration-color', 'text-transform',
    'white-space', 'word-break', 'text-indent', 'vertical-align',
    'direction', 'unicode-bidi', 'writing-mode',
    'margin-top', 'margin-right', 'margin-bottom', 'margin-left',
    'padding-top', 'padding-right', 'padding-bottom', 'padding-left',
    'border-top-width', 'border-right-width', 'border-bottom-width', 'border-left-width',
    'border-top-color', 'border-right-color', 'border-bottom-color', 'border-left-color',
    'border-top-style', 'border-right-style', 'border-bottom-style', 'border-left-style',
    'border-top-left-radius', 'border-top-right-radius',
    'border-bottom-right-radius', 'border-bottom-left-radius',
    'width', 'height', 'min-width', 'min-height', 'max-width', 'max-height',
    'flex-direction', 'flex-wrap', 'flex-grow', 'flex-shrink', 'flex-basis',
    'align-items', 'align-self', 'align-content', 'justify-content',
    'gap', 'row-gap', 'column-gap', 'order',
    'grid-template-columns', 'grid-template-rows', 'grid-column', 'grid-row',
    'transform', 'box-shadow', 'text-shadow', 'object-fit', 'aspect-ratio',
    'list-style-type', 'list-style-position', 'cursor',
  ];
  const SKIP = new Set([
    'SCRIPT', 'STYLE', 'HEAD', 'META', 'LINK', 'NOSCRIPT', 'TEMPLATE',
    'TITLE', 'BASE', 'SOURCE', 'TRACK',
  ]);
  const originEl = document.querySelector('#qa') || document.body;
  const origin = originEl.getBoundingClientRect();
  let nextId = 0;
  let textRunCount = 0;

  const rel = (b) => ({
    x: +(b.left - origin.left).toFixed(2),
    y: +(b.top - origin.top).toFixed(2),
    w: +b.width.toFixed(2),
    h: +b.height.toFixed(2),
  });

  const styleOf = (el) => {
    const cs = getComputedStyle(el);
    const out = {};
    for (const p of PROPS) {
      const v = cs.getPropertyValue(p);
      if (v && v !== 'none' && v !== 'normal' && v !== 'auto') out[p] = v;
    }
    return out;
  };

  const attrsOf = (el) => {
    const out = {};
    for (const a of el.attributes) {
      if (/^(class|id|lang|dir|title|data-[\w-]+|aria-[\w-]+|colspan|rowspan|alt)$/.test(a.name)) {
        out[a.name] = a.value.slice(0, 300);
      }
    }
    return out;
  };

  const rectOfNode = (node) => {
    const r = document.createRange();
    r.selectNodeContents(node);
    const b = r.getBoundingClientRect();
    r.detach?.();
    return rel(b);
  };

  // Split a text node into per-line runs by probing each character's top.
  // Capped so pathological templates cannot stall the compiler.
  const runsOf = (node) => {
    const text = node.data;
    if (!text.trim()) return [];
    if (text.length > 1500) {
      textRunCount += 1;
      return [{ text, rect: rectOfNode(node) }];
    }
    const r = document.createRange();
    const lines = new Map();
    for (let i = 0; i < text.length; i++) {
      r.setStart(node, i);
      r.setEnd(node, i + 1);
      const b = r.getBoundingClientRect();
      const key = Math.round(b.top);
      let line = lines.get(key);
      if (!line) {
        line = { text: '', left: b.left, right: b.right, top: b.top, bottom: b.bottom };
        lines.set(key, line);
      }
      // A character the browser laid out with zero width was discarded by the
      // CSS white-space processing: the newline and the indentation that
      // templates put inside a field, or the second space of a collapsed
      // sequence. Keeping it would make the native renderer draw the text at
      // the wrong offset, because the run rect was measured on the collapsed
      // text.
      if (b.width > 0) {
        line.text += text[i];
      }
      line.left = Math.min(line.left, b.left);
      line.right = Math.max(line.right, b.right);
      line.top = Math.min(line.top, b.top);
      line.bottom = Math.max(line.bottom, b.bottom);
    }
    r.detach?.();
    const runs = [...lines.values()]
      .sort((a, b) => a.top - b.top)
      .filter((l) => l.text !== '')
      .map((l) => ({
        text: l.text,
        rect: rel({
          left: l.left, right: l.right, top: l.top, bottom: l.bottom,
          width: l.right - l.left, height: l.bottom - l.top,
        }),
      }));
    textRunCount += runs.length;
    return runs;
  };

  const actionsOf = (el) => {
    const actions = [];
    const cls = (el.className && typeof el.className === 'string') ? el.className : '';
    const audioRef = el.getAttribute('data-ir-audio') || el.getAttribute('data-ir-tts');
    if (audioRef) {
      // Anki autoplays audio inside #autoplay / .autoplay as soon as the side
      // is shown. Freeze that as a load-time behavior rather than losing it.
      const auto = !!el.closest('#autoplay, .autoplay');
      return [{
        on: auto ? 'load' : 'click', kind: 'play-audio',
        trigger: auto ? 'auto' : 'click', src: audioRef,
      }];
    }
    const typeRef = el.getAttribute('data-ir-type');
    if (typeRef) {
      return [{ on: 'input', kind: 'check-answer', trigger: 'input', target: typeRef }];
    }
    for (const g of hoverGroups) {
      let matched = false;
      try { matched = el.matches(g.selector); } catch { /* invalid selector */ }
      if (matched) actions.push({
        on: 'click', kind: 'show-panel', trigger: 'tap', group: g.group,
      });
    }
    const onclick = el.getAttribute('onclick');
    if (onclick) {
      if (/play|audio|sound|replay/i.test(onclick) || /\b(soundLink|replay-button|play-button)\b/.test(cls)) {
        actions.push({ on: 'click', kind: 'play-audio', trigger: 'click' });
      } else {
        // Inline handlers in this collection are all host commands (feedback(),
        // lookUp(), toggle_jp1k_furigana(), ...), NOT DOM toggles. Keep them as
        // explicit host-command primitives so the runtime can dispatch them.
        const fn = (/(?:^|[^\w])([A-Za-z_$][\w$]*)\s*\(/.exec(onclick) || [])[1] || '';
        const command = HOST_COMMANDS[fn.toLowerCase()] || 'unmapped';
        actions.push({
          on: 'click', kind: 'host-command', trigger: 'click',
          command, origin: onclick.slice(0, 120),
        });
      }
    } else if (/\b(soundLink|replay-button|play-button)\b/.test(cls)) {
      actions.push({ on: 'click', kind: 'play-audio', trigger: 'click' });
    }
    const href = el.getAttribute('href');
    if (href && /^(https?:)?\/\//.test(href)) {
      actions.push({ on: 'click', kind: 'open-link', trigger: 'click', href });
    }
    if (/\bcloze\b/i.test(cls)) {
      actions.push({ on: 'reveal', kind: 'reveal-cloze', target: el.id || undefined });
    }
    return actions;
  };

  const typeOf = (el) => {
    const tag = el.tagName.toUpperCase();
    if (el.hasAttribute('data-ir-type')) return 'input';
    if (el.hasAttribute('data-ir-audio') || el.hasAttribute('data-ir-tts')) return 'audio';
    if (tag === 'IMG' || tag === 'PICTURE') return 'image';
    if (tag === 'SVG') return 'svg';
    if (tag === 'AUDIO' || tag === 'VIDEO') return 'audio';
    if (tag === 'BR' || tag === 'HR') return 'break';
    if (tag === 'RUBY') return 'ruby';
    const cls = (el.className && typeof el.className === 'string') ? el.className : '';
    if (/\bcloze\b/i.test(cls)) return 'cloze';
    return 'box';
  };

  const visit = (node) => {
    if (node.nodeType === Node.TEXT_NODE) {
      const text = node.data;
      if (!text.trim()) return null;
      return {
        id: nextId++, type: 'text', text,
        style: {}, rect: rectOfNode(node), runs: runsOf(node), children: [],
      };
    }
    if (node.nodeType !== Node.ELEMENT_NODE) return null;
    const el = node;
    if (SKIP.has(el.tagName.toUpperCase())) return null;
    const item = {
      id: nextId++,
      type: typeOf(el),
      tag: el.tagName.toLowerCase(),
      attrs: attrsOf(el),
      style: styleOf(el),
      rect: rel(el.getBoundingClientRect()),
      children: [],
      actions: actionsOf(el),
    };
    // Set AFTER attrsOf() so the marker never leaks into the IR.
    el.dataset.irNodeId = String(item.id);
    if (item.type === 'image' || item.type === 'audio' || item.type === 'svg') {
      item.src = el.getAttribute('data-ir-audio')
        || el.getAttribute('data-ir-tts')
        || el.getAttribute('src')
        || el.getAttribute('data-src')
        || undefined;
      if (item.type === 'svg' && !item.src) {
        // Hoisting an inline SVG into a sidecar file tears it out of the
        // document, so every rule that painted it (fill, stroke, stroke-width)
        // is lost. Bake the resolved values into the markup, otherwise the
        // native renderer draws the shape with the wrong colours.
        const SHAPES = 'circle,path,rect,ellipse,polygon,polyline,line';
        const clone = el.cloneNode(true);
        const sources = [el, ...el.querySelectorAll(SHAPES)];
        const targets = [clone, ...clone.querySelectorAll(SHAPES)];
        for (let i = 0; i < sources.length && i < targets.length; i += 1) {
          const cs = getComputedStyle(sources[i]);
          const dst = targets[i];
          const fill = cs.fill;
          if (fill && fill !== 'none') dst.setAttribute('fill', fill);
          const stroke = cs.stroke;
          if (stroke && stroke !== 'none') {
            dst.setAttribute('stroke', stroke);
            const width = cs.strokeWidth;
            if (width && width !== '0px') dst.setAttribute('stroke-width', width);
          }
        }
        item._markup = clone.outerHTML;
      }
    }
    for (const child of el.childNodes) {
      const c = visit(child);
      if (c) item.children.push(c);
    }
    return item;
  };

  const root = visit(originEl);
  window.__irStyleProps = PROPS;
  const bodyRect = document.body.getBoundingClientRect();

  // The tree starts at #qa, so the page frame (html/body background, border,
  // padding) would otherwise be lost. Capture it separately: a renderer that
  // only knows the tree paints the card on a blank sheet, while Anki shows a
  // grey card frame around it.
  const pageStyle = {};
  // Body first: the card class lives on <body>, so its background is the one
  // the user actually sees. <html> only fills in the properties body leaves
  // untouched (body is usually transparent).
  for (const el of [document.body, document.documentElement]) {
    const cs = getComputedStyle(el);
    for (const p of PROPS) {
      const v = cs.getPropertyValue(p);
      if (v && v !== 'none' && v !== 'normal' && v !== 'auto' && !(p in pageStyle)) {
        pageStyle[p] = v;
      }
    }
  }

  return {
    root,
    page: pageStyle,
    node_count: nextId,
    text_run_count: textRunCount,
    width: +origin.width.toFixed(2),
    height: +Math.max(bodyRect.height, origin.height).toFixed(2),
    trace: (window.__irTrace || []).map((t) => ({ ...t })),
    unsupported: [...(window.__irUnsupported || [])],
    hover_groups: hoverGroups,
    hover_rule_count: hoverRuleCount,
  };
}

/** Sampling pass: computed style of every node, keyed by the marker above.
 *  Self-contained because page.evaluate() serializes the function body. */
function collectStyles() {
  const props = window.__irStyleProps || [];
  const out = {};
  for (const el of document.querySelectorAll('[data-ir-node-id]')) {
    const cs = getComputedStyle(el);
    const o = {};
    for (const p of props) {
      const v = cs.getPropertyValue(p);
      if (v) o[p] = v;
    }
    out[el.dataset.irNodeId] = o;
  }
  return out;
}

function scrubDeltas(deltas, warnings) {
  for (const [group, byNode] of Object.entries(deltas || {})) {
    for (const [id, st] of Object.entries(byNode)) {
      for (const [k, v] of Object.entries(st)) {
        if (typeof v === 'string' && /(var\(|calc\(|url\(|attr\()/i.test(v)) {
          delete st[k];
          warnings.push(`hover delta ${group}/${id}: dropped unresolved ${k}`);
        }
      }
    }
  }
  return deltas;
}

function makeServer(bundle, bundleManifest) {
  const mediaDir = path.resolve(bundle, bundleManifest.media_dir || 'media');
  return http.createServer((req, res) => {
    const u = new URL(req.url, 'http://127.0.0.1');
    const name = decodeURIComponent(u.pathname.replace(/^\/+/, ''));
    const side = u.searchParams.get('side') || 'question';
    const variantKey = u.searchParams.get('variant') || bundleManifest.variants[0];
    let variant;
    try { variant = parseVariant(variantKey); } catch { variant = { theme: 'light', width: 800, scale: 1 }; }

    if (!name || name === 'index.html') {
      const file = side === 'answer' ? bundleManifest.answer : bundleManifest.question;
      const fragment = fs.readFileSync(path.join(bundle, file), 'utf8');
      const html = harness({ side, variant, fragment, cssName: bundleManifest.css });
      res.writeHead(200, { 'content-type': 'text/html; charset=utf-8' });
      return res.end(html);
    }
    if (name === bundleManifest.css) {
      res.writeHead(200, { 'content-type': MIME['.css'] });
      return res.end(fs.readFileSync(path.join(bundle, bundleManifest.css)));
    }
    const safe = path.basename(name);
    const p = path.join(mediaDir, safe);
    if (fs.existsSync(p) && fs.statSync(p).isFile()) {
      res.writeHead(200, { 'content-type': MIME[path.extname(safe).toLowerCase()] || 'application/octet-stream' });
      return res.end(fs.readFileSync(p));
    }
    res.writeHead(404);
    res.end('not found');
  });
}

/** Only assets the bundle manifest claims belong to this card. A shared media
 *  cache may contain files from other cards; they must not leak into this IR. */
function collectAssets(bundle, manifest) {
  const mediaDir = path.resolve(bundle, manifest.media_dir || 'media');
  const assets = [];
  for (const a of manifest.assets || []) {
    const name = path.basename(a.name);
    const p = path.join(mediaDir, name);
    if (!fs.existsSync(p) || !fs.statSync(p).isFile()) continue;
    const buf = fs.readFileSync(p);
    assets.push({ name, sha256: sha256(buf), kind: a.kind || 'other', bytes: buf.length });
  }
  return assets;
}

/**
 * Asks Chromium which platform font it used for each text node.
 *
 * The CSS font stack is only a wish list: the browser walks it per character
 * and falls back to the system faces, so the face that actually painted the
 * glyphs can differ from the first entry of the stack. The native renderer
 * needs the same answer, otherwise the two engines draw different typefaces
 * and every pixel comparison of a text run fails.
 */
async function collectFontReport(page, context) {
  const report = { faces: [], perNode: {} };
  try {
    report.faces = await page.evaluate(() => {
      const out = [];
      for (const face of document.fonts) {
        out.push({ family: face.family, status: face.status, weight: face.weight, style: face.style });
      }
      return out;
    });

    const cdp = await context.newCDPSession(page);
    await cdp.send('DOM.enable');
    await cdp.send('CSS.enable');
    const { root } = await cdp.send('DOM.getDocument', { depth: -1, pierce: true });

    const textNodes = [];
    const walk = (node) => {
      if (!node) return;
      if (node.nodeType === 3 && node.nodeValue && node.nodeValue.trim()) {
        textNodes.push(node);
      }
      for (const child of node.children || []) walk(child);
    };
    walk(root);

    for (const node of textNodes) {
      try {
        const fonts = await cdp.send('CSS.getPlatformFontsForNode', { nodeId: node.nodeId });
        const families = (fonts.fonts || []).map((f) => f.familyName);
        if (families.length) {
          report.perNode[node.nodeValue.trim().slice(0, 40)] = families;
        }
      } catch (e) {
        /* text node without a layout box */
      }
    }
  } catch (e) {
    report.error = String(e && e.message ? e.message : e);
  }
  return report;
}

/**
 * Extract inline SVG markup into sidecar files; never keep HTML in the IR.
 */
function hoistInlineSvg(node, assetsDir, assets, warnings) {
  if (!node) return;
  if (node.type === 'svg' && node._markup) {
    const markup = node._markup;
    delete node._markup;
    // Name the asset after its content, not after the node id: node ids are
    // per card, so a shared assets directory would otherwise collide as soon
    // as two cards both own a "node-31.svg".
    const buf = Buffer.from(markup, 'utf8');
    const digest = sha256(buf);
    const name = `svg-${digest.slice(0, 16)}.svg`;
    fs.mkdirSync(assetsDir, { recursive: true });
    fs.writeFileSync(path.join(assetsDir, name), buf);
    node.src = name;
    assets.push({ name, sha256: digest, kind: 'svg', bytes: buf.length });
    warnings.push(`inline SVG on node ${node.id} hoisted to ${name}`);
  }
  for (const c of node.children || []) hoistInlineSvg(c, assetsDir, assets, warnings);
}

/** Strip any value that still needs a CSS engine at runtime. */
function scrubStyle(node, warnings) {
  if (!node) return;
  for (const [k, v] of Object.entries(node.style || {})) {
    if (typeof v === 'string' && /(var\(|calc\(|url\(|attr\()/i.test(v)) {
      delete node.style[k];
      warnings.push(`node ${node.id}: dropped unresolved ${k}=${v.slice(0, 80)}`);
    }
  }
  for (const c of node.children || []) scrubStyle(c, warnings);
}

function behaviorsFrom(trace) {
  const out = [];
  for (const t of trace) {
    const api = t.api;
    if (/playAudio|play_audio|pycmd.*play|\bsound\b/i.test(api)) {
      out.push({ kind: 'play-audio', origin: api, trigger: 'click' });
    } else if (/reveal|cloze|showAnswer/i.test(api)) {
      out.push({ kind: 'reveal-cloze', origin: api, trigger: 'click' });
    } else if (/openLink|href/i.test(api)) {
      out.push({ kind: 'open-link', origin: api, trigger: 'click' });
    }
  }
  return out.slice(0, 50);
}

function audioBehaviors(sides) {
  const seen = new Set();
  const out = [];
  const walk = (n) => {
    if (!n) return;
    if (n.type === 'audio' && n.src && !seen.has(n.src)) {
      seen.add(n.src);
      const a = (n.actions || []).find((x) => x.kind === 'play-audio');
      out.push({
        kind: 'play-audio', src: n.src,
        trigger: a?.trigger || 'click', on: a?.on || 'click',
        origin: 'audio-host-marker',
      });
    }
    for (const c of n.children || []) walk(c);
  };
  for (const side of ['question', 'answer']) {
    for (const frame of Object.values(sides[side] || {})) walk(frame.root);
  }
  return out;
}

async function main() {
  const args = parseArgs(process.argv.slice(2));
  const bundle = path.resolve(args.bundle);
  const manifest = JSON.parse(fs.readFileSync(path.join(bundle, 'bundle.json'), 'utf8'));
  const variants = (args.variants
    ? args.variants.split(',').map((s) => s.trim()).filter(Boolean)
    : manifest.variants
  ).map(parseVariant);

  const outPath = path.resolve(args.out || path.join(bundle, `${manifest.notetype.replace(/[^\w.-]/g, '_')}.card.json`));
  const assetsDir = path.join(path.dirname(outPath), 'assets');
  const shotDir = path.join(path.dirname(outPath), 'screenshots', slug(manifest.notetype));
  if (args.screenshots) fs.mkdirSync(shotDir, { recursive: true });

  const server = makeServer(bundle, manifest);
  await new Promise((r) => server.listen(0, '127.0.0.1', r));
  const base = `http://127.0.0.1:${server.address().port}/`;

  const browser = await chromium.launch({ headless: true });
  const chromiumVersion = browser.version();
  const warnings = [];
  const unsupported = new Set();
  const traceAll = [];
  const sides = { question: {}, answer: {} };

  try {
    for (const variant of variants) {
      const context = await browser.newContext({
        viewport: { width: variant.width, height: 1200 },
        deviceScaleFactor: 1,
        colorScheme: variant.theme === 'dark' ? 'dark' : 'light',
      });
      const page = await context.newPage();
      await page.addInitScript({ path: HOST_STUBS });
      page.on('console', (m) => {
        if (m.type() === 'error' && /css|stylesheet/i.test(m.text())) {
          warnings.push(`css: ${m.text().slice(0, 160)}`);
        }
      });
      page.on('pageerror', (e) => warnings.push(`js: ${e.message.slice(0, 160)}`));

      for (const side of ['question', 'answer']) {
        const url = `${base}?side=${side}&variant=${encodeURIComponent(variant.key)}`;
        await page.goto(url, { waitUntil: 'load', timeout: 120000 });
        // Anki reviewer calls these hooks after injecting the fragment.
        await page.evaluate(() => {
          for (const fn of window.onUpdateHook || []) { try { fn(); } catch { /* recorded below */ } }
          for (const fn of window.onShownHook || []) { try { fn(); } catch { /* recorded below */ } }
        });
        await page.evaluate(() => document.fonts.ready);
        await page.evaluate(() => new Promise((r) => requestAnimationFrame(() => requestAnimationFrame(r))));

        // Which faces did the browser actually use? The CSS stack alone does
        // not tell: the browser resolves it per character, and the answer
        // decides whether the native renderer has to mirror the browser or
        // the other way round.
        const fontReport = await collectFontReport(page, context);

        const frame = await page.evaluate(serializeDom);
        const hoverGroups = (frame.hover_groups || []).slice(0, 3);
        const hoverRuleCount = frame.hover_rule_count || 0;
        delete frame.hover_groups;
        frame.hover_trigger_count = hoverGroups.length;
        if (hoverGroups.length) {
          const baseline = await page.evaluate(collectStyles);
          const deltas = {};
          for (const g of hoverGroups) {
            try { await page.hover(g.selector, { timeout: 2000 }); } catch { continue; }
            const now = await page.evaluate(collectStyles);
            const diff = {};
            for (const [id, st] of Object.entries(now)) {
              const d = {};
              for (const [k, v] of Object.entries(st)) {
                if ((baseline[id] || {})[k] !== v) d[k] = v;
              }
              if (Object.keys(d).length) diff[id] = d;
            }
            deltas[g.group] = diff;
          }
          frame.hover_deltas = scrubDeltas(deltas, warnings);
          await page.mouse.move(0, 0); // leave hover state before screenshot
          if (hoverRuleCount > hoverGroups.length) {
            warnings.push(`hover rules: ${hoverRuleCount} found, sampled ${hoverGroups.length}`);
          }
        }
        // Distinguish "no hover rules in CSS" from "rules exist but the plugin
        // JS never created the trigger element on this particular card".
        if (hoverRuleCount && !hoverGroups.length) {
          const msg = `hover rules: ${hoverRuleCount} stylesheet rules, 0 live triggers in this card DOM`;
          if (!warnings.includes(msg)) warnings.push(msg);
        }
        frame.font_report = fontReport;
        for (const u of frame.unsupported) unsupported.add(u);
        for (const t of frame.trace) {
          const hit = traceAll.find((x) => x.api === t.api);
          if (hit) hit.count += t.count; else traceAll.push({ ...t });
        }
        delete frame.trace;
        delete frame.unsupported;
        hoistInlineSvg(frame.root, assetsDir, [], warnings);
        scrubStyle(frame.root, warnings);
        sides[side][variant.key] = frame;

        if (args.screenshots) {
          const shotName = `${side}_${variant.key.replace(/[^\w.-]/g, '_')}`;
          await page.screenshot({
            path: path.join(shotDir, `${shotName}.png`),
            fullPage: true,
          });
          // Element-clipped shot of #qa: this is exactly the box the native
          // renderer draws (the IR root rect), so the QA gate can diff the two
          // pixel by pixel instead of eyeballing a full page.
          const qa = await page.$('#qa');
          if (qa) {
            await qa.screenshot({ path: path.join(shotDir, `${shotName}_card.png`) });
          }
        }
      }
      await context.close();
    }
  } finally {
    await browser.close();
    server.close();
  }

  const qBuf = fs.readFileSync(path.join(bundle, manifest.question));
  const aBuf = fs.readFileSync(path.join(bundle, manifest.answer));
  const cssBuf = fs.readFileSync(path.join(bundle, manifest.css));
  const assets = collectAssets(bundle, manifest);
  // Inline SVGs were hoisted; fold them into the asset list.
  for (const f of fs.existsSync(assetsDir) ? fs.readdirSync(assetsDir) : []) {
    if (!f.startsWith('svg-') || assets.some((a) => a.name === f)) continue;
    const buf = fs.readFileSync(path.join(assetsDir, f));
    assets.push({ name: f, sha256: sha256(buf), kind: 'svg', bytes: buf.length });
  }
  for (const r of manifest.unresolved_refs || []) warnings.push(`unresolved media ref: ${r}`);

  const ir = {
    ir_version: SCHEMA_VERSION,
    card_id: manifest.card_id,
    notetype: manifest.notetype,
    layout_mode: 'bounds',
    source: {
      template_sha256: sha256(Buffer.concat([qBuf, aBuf])),
      css_sha256: sha256(cssBuf),
      compiler: `compile_card.mjs@${SCHEMA_VERSION}`,
      chromium: chromiumVersion,
      compiled_at: new Date().toISOString(),
      collection: manifest.collection,
      bundle: bundle,
    },
    assets,
    variants: variants.map((v) => v.key),
    sides,
    behaviors: [...audioBehaviors(sides), ...behaviorsFrom(traceAll)],
    trace: traceAll,
    warnings,
    unsupported: [...unsupported],
  };

  // Surface host semantics the runtime still has to implement.
  const unmapped = new Set();
  const scanActions = (n) => {
    for (const a of n.actions || []) if (a.kind === 'host-command' && a.command === 'unmapped') {
      unmapped.add(a.origin);
    }
    for (const c of n.children || []) scanActions(c);
  };
  for (const side of ['question', 'answer']) {
    for (const frame of Object.values(sides[side])) scanActions(frame.root);
  }
  for (const o of unmapped) warnings.push(`unmapped host command: ${o}`);
  for (const a of assets.filter((x) => x.kind === 'font' && /\.woff2?$/i.test(x.name))) {
    warnings.push(`font ${a.name} is woff2: QFontDatabase/Android Typeface cannot load it; needs build-time conversion`);
  }

  const result = validate(ir);
  if (!result.ok) {
    console.error('IR validation FAILED:');
    for (const e of result.errors) console.error('  -', e);
    process.exitCode = 1;
  }
  fs.writeFileSync(outPath, JSON.stringify(ir, null, 2));
  console.log(JSON.stringify({
    out: outPath,
    bytes: fs.statSync(outPath).size,
    valid: result.ok,
    errors: result.errors,
    variants: ir.variants,
    nodes: Object.fromEntries(
      ['question', 'answer'].map((s) => [s, Object.fromEntries(
        Object.entries(ir.sides[s]).map(([k, f]) => [k, { nodes: f.node_count, runs: f.text_run_count, height: f.height }])
      )])
    ),
    assets: assets.length,
    behaviors: ir.behaviors.length,
    trace: traceAll.length,
    unsupported: ir.unsupported,
    warnings: warnings.slice(0, 8),
  }, null, 2));
}

main().catch((e) => { console.error(e); process.exit(1); });
