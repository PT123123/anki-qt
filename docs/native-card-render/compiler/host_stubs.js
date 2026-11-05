/* Compilation-time host shim. Injected with page.addInitScript() before any
 * template script runs. It does NOT emulate a browser: it only replaces the
 * host-provided APIs that Anki templates call, and records those calls so the
 * behavior runtime can be aligned. Any call the IR cannot represent is marked
 * unsupported so the card falls back to WebView instead of compiling wrongly.
 *
 * IMPORTANT: the harness must provide #quiz / #qa / .card.card1 — Anki template
 * JS (e.g. setAnkiWebAudio()) bails out when #quiz is missing, which would make
 * the compiled tree silently differ from a real review.
 */
(() => {
  const trace = [];
  const unsupported = new Set();

  const record = (api, args) => {
    const short = String(api);
    const hit = trace.find((x) => x.api === short);
    if (hit) {
      hit.count += 1;
    } else {
      trace.push({
        api: short,
        args: (args || []).map((a) => String(a).slice(0, 160)).slice(0, 4),
        count: 1,
      });
    }
    // setTimeout is intentionally NOT listed: the shim executes it synchronously
    // so deterministic DOM edits are still captured in the compiled tree.
    if (/^(fetch|XMLHttpRequest|setInterval|eval|localStorage|sessionStorage|MathJax|WebSocket|importScripts)/.test(short)) {
      unsupported.add(short);
    }
    // Image occlusion masks are drawn at runtime by the host via canvas; there
    // is no DOM tree for the compiler to freeze. Compile must refuse, otherwise
    // we would silently emit a card with no masks at all.
    if (/imageOcclusion/i.test(short)) unsupported.add(short);
  };

  const stub = (prefix) => {
    const fn = function () {};
    return new Proxy(fn, {
      apply(_t, _this, args) {
        record(prefix, args);
        return undefined;
      },
      get(_t, key) {
        if (key === Symbol.toPrimitive) return () => `[ir-stub ${prefix}]`;
        if (key === 'toString' || key === 'valueOf') return () => `[ir-stub ${prefix}]`;
        if (key === 'then') return undefined; // never be treated as a thenable
        return stub(`${prefix}.${String(key)}`);
      },
      set(_t, key, value) {
        record(`${prefix}.set.${String(key)}`, [value]);
        return true;
      },
    });
  };

  window.__irCompiling = true;
  window.__irTrace = trace;
  window.__irUnsupported = unsupported;

  // Anki desktop / AnkiDroid reviewer hooks
  window.onUpdateHook = [];
  window.onShownHook = [];
  window.onShowAnswerHook = [];

  window.pycmd = (...args) => record('pycmd', args);
  window.anki = stub('anki');
  window.AnkiDroid = stub('AnkiDroid');
  window.AnkiDroidJS = stub('AnkiDroidJS');
  window.web = stub('web');
  window.bridgeCommand = (...args) => record('bridgeCommand', args);

  // Common template globals
  window.isAndroid = () => false;
  window.isDesktop = () => true;
  window.matchMedia = (q) => ({
    media: q,
    matches: false,
    addListener() {},
    removeListener() {},
    addEventListener() {},
    removeEventListener() {},
  });

  // Detect dynamic work the compiler cannot freeze into a static tree.
  const origFetch = window.fetch;
  window.fetch = (...args) => {
    record('fetch', args);
    return origFetch ? origFetch.apply(window, args) : Promise.reject(new Error('ir: fetch disabled'));
  };
  const origTimeout = window.setTimeout;
  window.setTimeout = (fn, ms, ...rest) => {
    record('setTimeout', [String(fn).slice(0, 80), ms]);
    // Execute synchronously so deterministic DOM edits are still captured.
    if (typeof fn === 'function') {
      try { fn(); } catch (e) { record('setTimeout.error', [e.message]); }
      return 0;
    }
    return origTimeout(fn, ms, ...rest);
  };
})();
