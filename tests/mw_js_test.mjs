// Browser-level tests for web/mw.js using a minimal DOM shim.
// Run with: node tests/mw_js_test.mjs
//
// These tests exercise the pure-JS parts of mw.js: parseTriggers,
// collectValues, swapOutOfBand — without a real browser.

import { readFileSync } from 'fs';
import { fileURLToPath } from 'url';
import { dirname, join } from 'path';

const here = dirname(fileURLToPath(import.meta.url));
const mwJsPath = join(here, '..', 'web', 'mw.js');
const source = readFileSync(mwJsPath, 'utf-8');

let failures = 0;
function check(cond, msg) {
  if (!cond) {
    console.error(`FAIL: ${msg}`);
    ++failures;
  } else {
    console.log(`ok: ${msg}`);
  }
}

// --- Minimal DOM shim ---------------------------------------------------------

// Very small HTML parser: handles elements with attributes and text content.
// Enough for swapOutOfBand tests (OOB fragments like <div id="x" hx-swap-oob>text</div>).
function parseHtml(html) {
  const root = new Element('template-root');
  const stack = [root];
  let i = 0;
  while (i < html.length) {
    if (html[i] === '<') {
      if (html.startsWith('<!--', i)) { i = html.indexOf('-->', i) + 3; continue; }
      const close = html.indexOf('>', i);
      const tagContent = html.slice(i + 1, close);
      if (tagContent.startsWith('/')) {
        stack.pop();
        i = close + 1;
        continue;
      }
      const selfClose = tagContent.endsWith('/');
      const inner = selfClose ? tagContent.slice(0, -1) : tagContent;
      const spaceIdx = inner.search(/\s/);
      const tag = spaceIdx < 0 ? inner : inner.slice(0, spaceIdx);
      const attrStr = spaceIdx < 0 ? '' : inner.slice(spaceIdx + 1);
      const el = new Element(tag);
      // Parse attributes: name="value" or bare name
      const attrRe = /(\w[\w-]*)\s*(?:=\s*"([^"]*)")?/g;
      let m;
      while ((m = attrRe.exec(attrStr))) {
        el.setAttribute(m[1], m[2] ?? '');
      }
      stack[stack.length - 1].append(el);
      if (!selfClose && !['input', 'br', 'hr', 'img', 'meta', 'link'].includes(tag)) {
        stack.push(el);
      }
      i = close + 1;
    } else {
      const next = html.indexOf('<', i);
      const text = html.slice(i, next < 0 ? html.length : next);
      if (text.trim()) {
        const t = new Element('#text');
        t._textContent = text;
        stack[stack.length - 1].append(t);
      }
      i = next < 0 ? html.length : next;
    }
  }
  return root.children;
}

class Element {
  constructor(tag) {
    this.tagName = tag.toUpperCase();
    this.attributes = {};
    this.children = [];
    this.parentNode = null;
    this._textContent = '';
    this._innerHTML = '';
    this.value = '';
    this.checked = false;
    this.disabled = false;
    this.type = '';
    this.name = '';
    this.id = '';
    this.selectionStart = null;
    this.selectionEnd = null;
    this.isConnected = true;
    this.listeners = {};
    // For <template> elements: content is a DocumentFragment-like object
    if (tag.toLowerCase() === 'template') {
      this.content = new Element('#fragment');
    }
  }
  setAttribute(k, v) { this.attributes[k] = String(v); if (k === 'id') this.id = v; if (k === 'name') this.name = v; if (k === 'type') this.type = v; }
  getAttribute(k) { return this.attributes[k] ?? null; }
  hasAttribute(k) { return k in this.attributes; }
  removeAttribute(k) { delete this.attributes[k]; }
  append(...nodes) { for (const n of nodes) { n.parentNode = this; this.children.push(n); } }
  prepend(...nodes) { for (const n of nodes.reverse()) { n.parentNode = this; this.children.unshift(n); } }
  remove() { if (this.parentNode) { const i = this.parentNode.children.indexOf(this); if (i >= 0) this.parentNode.children.splice(i, 1); this.isConnected = false; } }
  replaceWith(node) {
    if (!this.parentNode) return;
    const idx = this.parentNode.children.indexOf(this);
    this.parentNode.children[idx] = node;
    node.parentNode = this.parentNode;
    this.isConnected = false;
  }
  addEventListener(type, fn) { (this.listeners[type] ??= []).push(fn); }
  removeEventListener(type, fn) {
    if (this.listeners[type]) this.listeners[type] = this.listeners[type].filter(f => f !== fn);
  }
  querySelectorAll(sel) {
    // Supports comma-separated selectors: 'tag[attr]', 'tag', '[attr]'
    const sels = sel.split(',').map(s => s.trim());
    const results = [];
    const walk = (el) => {
      for (const c of el.children) {
        if (sels.some(s => matches(c, s))) results.push(c);
        walk(c);
      }
    };
    walk(this);
    return results;
  }
  contains(el) {
    if (el === this) return true;
    return this.children.some(c => c.contains(el));
  }
  focus() {}
  setSelectionRange(s, e) { this.selectionStart = s; this.selectionEnd = e; }
  closest(sel) {
    let el = this;
    while (el) { if (matches(el, sel)) return el; el = el.parentNode; }
    return null;
  }
  set innerHTML(html) {
    this._innerHTML = html;
    this.children = [];
    const parsed = parseHtml(html);
    for (const el of parsed) this.append(el);
    // For template elements, also populate .content
    if (this.content) {
      this.content.children = [];
      for (const el of parsed) this.content.append(el);
    }
  }
  get innerHTML() { return this._innerHTML ?? ''; }
  get textContent() { return this._textContent; }
  set textContent(v) { this._textContent = v; }
}

function matches(el, sel) {
  // [hx-post]
  if (sel.startsWith('[') && sel.endsWith(']')) return el.hasAttribute(sel.slice(1, -1));
  // tag[attr]
  const m = sel.match(/^(\w+)\[(.+)\]$/);
  if (m) return el.tagName === m[1].toUpperCase() && el.hasAttribute(m[2]);
  // tag
  return el.tagName === sel.toUpperCase();
}

// --- Extract and test parseTriggers -------------------------------------------

// parseTriggers is not exported, so we test it indirectly by evaluating the
// source in a sandbox-like context. Instead, let's test the exported load()
// with a mock WASM module.

function makeMockModule() {
  let invalidateCb = null;
  return {
    css: () => '.mw-root{color:red}',
    onInvalidate: (cb) => { invalidateCb = cb; },
    _fireInvalidate: (rootId) => invalidateCb?.(rootId),
    mount: (page, rootId, params) => ({ html: `<div id="${rootId}" class="mw-root"><span>hello</span></div>` }),
    event: (rootId, target, values) => ({ html: `<div id="${rootId}" hx-swap-oob="true">updated</div>` }),
    refresh: (rootId) => ({ html: '' }),
    unmount: (rootId) => {},
    saveState: (rootId) => ({ data: 'state:' + rootId }),
    restoreState: (rootId, data) => {},
    saveSession: () => ({ data: 'session-data' }),
    restoreSession: (data) => {},
  };
}

// Set up global shims before importing mw.js
const globalDoc = new Element('document');
globalDoc.head = new Element('head');
globalDoc.body = new Element('body');
globalDoc.createElement = (tag) => new Element(tag);
globalDoc.getElementById = (id) => {
  const found = [];
  const walk = (el) => {
    if (el.id === id) found.push(el);
    for (const c of el.children) walk(c);
  };
  walk(globalDoc.body);
  return found[0] ?? null;
};
globalDoc.activeElement = null;

globalThis.document = globalDoc;
globalThis.window = {
  localStorage: (() => {
    const store = new Map();
    return {
      getItem: (k) => store.has(k) ? store.get(k) : null,
      setItem: (k, v) => store.set(k, String(v)),
      removeItem: (k) => store.delete(k),
    };
  })(),
  confirm: () => true,
};
globalThis.location = { href: '' };
globalThis.queueMicrotask = (fn) => Promise.resolve().then(fn);

const { load } = await import('data:text/javascript;base64,' + Buffer.from(source).toString('base64'));

async function test_mount_and_event() {
  const mod = makeMockModule();
  const mw = await load(() => Promise.resolve(mod));
  const host = new Element('section');
  host.id = 'app';
  globalDoc.body.append(host);

  const ui = mw.mount(host, 'counter', { foo: 'bar' });
  check(ui.rootId.includes('app-ui'), 'mount generates root id from host id');
  check(host.children.length > 0 || host.innerHTML.includes('mw-root'), 'mount sets host HTML');

  ui.unmount();
  check(host.innerHTML === '', 'unmount clears host');
}

async function test_persistence() {
  const mod = makeMockModule();
  // Pre-seed localStorage
  globalThis.window.localStorage.setItem('mw:session', 'session-data');
  let restored = null;
  mod.restoreSession = (data) => { restored = data; };

  const mw = await load(() => Promise.resolve(mod));
  check(restored === 'session-data', 'session state restored from localStorage on load');

  const host = new Element('section');
  host.id = 'persist-test';
  globalDoc.body.append(host);
  const ui = mw.mount(host, 'counter');
  // saveState should have been called (debounced), wait for it
  await new Promise(r => setTimeout(r, 300));
  const saved = globalThis.window.localStorage.getItem('mw:counter:' + ui.rootId);
  check(saved === 'state:' + ui.rootId, 'page state saved to localStorage after event');
  ui.unmount();
}

async function test_collect_values() {
  // Build a fake form tree and test that collectValues picks the right values.
  const root = new Element('div');
  root.id = 'root1';

  const text = new Element('input');
  text.setAttribute('type', 'text'); text.setAttribute('name', 'title'); text.value = 'hello'; text.disabled = false;
  root.append(text);

  const cb_on = new Element('input');
  cb_on.setAttribute('type', 'checkbox'); cb_on.setAttribute('name', 'flag'); cb_on.value = '1'; cb_on.checked = true;
  root.append(cb_on);

  const cb_off = new Element('input');
  cb_off.setAttribute('type', 'checkbox'); cb_off.setAttribute('name', 'off'); cb_off.value = '1'; cb_off.checked = false;
  root.append(cb_off);

  const sel = new Element('select');
  sel.setAttribute('name', 'pick'); sel.value = 'b';
  root.append(sel);

  const disabled_in = new Element('input');
  disabled_in.setAttribute('type', 'text'); disabled_in.setAttribute('name', 'skip'); disabled_in.value = 'x'; disabled_in.disabled = true;
  root.append(disabled_in);

  // Access collectValues via the module internals — re-evaluate source with an export shim
  const testSource = source + '\nexport { collectValues, parseTriggers, swapOutOfBand };';
  const mod = await import('data:text/javascript;base64,' + Buffer.from(testSource).toString('base64'));

  const vals = mod.collectValues(root);
  check(vals.title === 'hello', 'collectValues: text input included');
  check(vals.flag === '1', 'collectValues: checked checkbox included');
  check(!('off' in vals), 'collectValues: unchecked checkbox excluded');
  check(vals.pick === 'b', 'collectValues: select included');
  check(!('skip' in vals), 'collectValues: disabled input excluded');
}

async function test_parse_triggers() {
  const testSource = source + '\nexport { collectValues, parseTriggers, swapOutOfBand };';
  const mod = await import('data:text/javascript;base64,' + Buffer.from(testSource).toString('base64'));

  const btn = new Element('button');
  btn.setAttribute('hx-trigger', 'click');
  let t = mod.parseTriggers(btn);
  check(t.length === 1 && t[0].event === 'click', 'parseTriggers: simple click');

  const inp = new Element('input');
  inp.setAttribute('hx-trigger', "keyup[key=='Enter'], input changed delay:300ms");
  t = mod.parseTriggers(inp);
  check(t.length === 2, 'parseTriggers: two triggers parsed');
  check(t[0].event === 'keyup' && t[0].key === 'Enter', 'parseTriggers: key filter');
  check(t[1].event === 'input' && t[1].changed === true && t[1].delay === 300, 'parseTriggers: changed + delay');

  const noSpec = new Element('button');
  t = mod.parseTriggers(noSpec);
  check(t.length === 1 && t[0].event === 'click', 'parseTriggers: default click for button');

  const inpDefault = new Element('input');
  t = mod.parseTriggers(inpDefault);
  check(t[0].event === 'change', 'parseTriggers: default change for input');
}

async function test_oob_swap() {
  const testSource = source + '\nexport { collectValues, parseTriggers, swapOutOfBand };';
  const mod = await import('data:text/javascript;base64,' + Buffer.from(testSource).toString('base64'));

  // Build a DOM: <body><div id="region1"><span>old</span></div></body>
  const region = new Element('div');
  region.id = 'region1';
  const span = new Element('span');
  span._textContent = 'old';
  region.append(span);
  globalDoc.body.append(region);

  // OOB swap: replace region1 with new content
  mod.swapOutOfBand('<div id="region1" hx-swap-oob="true"><span>new</span></div>');
  const after = globalDoc.getElementById('region1');
  check(after !== null, 'OOB swap: element with same id still exists');
  check(after !== region, 'OOB swap: old element was replaced');
  check(!after.hasAttribute('hx-swap-oob'), 'OOB swap: hx-swap-oob attribute removed');
  const spanChild = after.children.find(c => c.tagName === 'SPAN');
  check(spanChild && spanChild.children.some(c => c._textContent === 'new'), 'OOB swap: new content present');

  // Non-OOB elements in the fragment are ignored
  const region2 = new Element('div');
  region2.id = 'region2';
  globalDoc.body.append(region2);
  mod.swapOutOfBand('<div id="ignored"><span>x</span></div><div id="region2" hx-swap-oob="true">updated</div>');
  check(globalDoc.getElementById('ignored') === null, 'OOB swap: non-OOB element not inserted');
  check(globalDoc.getElementById('region2').children[0]?._textContent === 'updated', 'OOB swap: second OOB element applied');
}

async function test_oob_swap_focus_restore() {
  const testSource = source + '\nexport { collectValues, parseTriggers, swapOutOfBand };';
  const mod = await import('data:text/javascript;base64,' + Buffer.from(testSource).toString('base64'));

  // Set up a DOM with an input that has focus
  const input = new Element('input');
  input.id = 'inp1';
  input.selectionStart = 2;
  input.selectionEnd = 4;
  globalDoc.body.append(input);
  globalDoc.activeElement = input;
  input.isConnected = true;

  // OOB swap replaces the focused input
  mod.swapOutOfBand('<input id="inp1" hx-swap-oob="true">');
  const newInput = globalDoc.getElementById('inp1');
  check(newInput !== null && newInput !== input, 'focus restore: element replaced');
  check(input.isConnected === false, 'focus restore: old element disconnected');
}

async function main() {
  await test_mount_and_event();
  await test_persistence();
  await test_collect_values();
  await test_parse_triggers();
  await test_oob_swap();
  await test_oob_swap_focus_restore();
  if (failures) {
    console.error(`\n${failures} test(s) failed`);
    process.exit(1);
  }
  console.log('\nall mw.js tests passed');
}

main();
