// mywicked browser runtime for UIs compiled to WebAssembly.
//
// The WASM module plays the server's role, so this file plays htmx's: it
// understands the small subset of htmx attributes mywicked emits (hx-post,
// hx-trigger, hx-confirm, hx-swap-oob) and calls the module synchronously.
//
//   import createApp from './app.js';   // Emscripten MODULARIZE + EXPORT_ES6 output
//   import { load } from './mw.js';
//   const mw = await load(createApp);
//   const ui = mw.mount(document.querySelector('#cart'), 'cart', { currency: 'EUR' });
//   ui.unmount();

let mountCount = 0;

// Persistence: save/restore page and session state to localStorage, keyed by
// page name + mount id. Enabled by default; pass { persist: false } to mount
// to opt out. State is saved after every event/refresh (debounced) and
// restored before the first render.
const store = window.localStorage;
const saveTimers = new Map();

function storageKey(page, rootId) {
  return `mw:${page}:${rootId}`;
}

function persistState(mod, page, rootId) {
  try {
    const r = mod.saveState(rootId);
    if (r?.data) store.setItem(storageKey(page, rootId), r.data);
  } catch (e) {
    console.warn('mywicked: save failed', e);
  }
}

function persistSession(mod) {
  try {
    const r = mod.saveSession();
    if (r?.data) store.setItem('mw:session', r.data);
  } catch (e) {
    console.warn('mywicked: session save failed', e);
  }
}

function scheduleSave(mod, page, rootId) {
  clearTimeout(saveTimers.get(rootId));
  saveTimers.set(rootId, setTimeout(() => {
    persistState(mod, page, rootId);
    persistSession(mod);
  }, 250));
}

function restoreState(mod, page, rootId) {
  try {
    const data = store.getItem(storageKey(page, rootId));
    if (data) mod.restoreState(rootId, data);
  } catch (e) {
    console.warn('mywicked: restore failed', e);
  }
}

function restoreSession(mod) {
  try {
    const data = store.getItem('mw:session');
    if (data) mod.restoreSession(data);
  } catch (e) {
    console.warn('mywicked: session restore failed', e);
  }
}

export async function load(factory) {
  const mod = await factory();

  // Prepended, so the site's own stylesheets win over the defaults.
  const style = document.createElement('style');
  style.textContent = mod.css();
  document.head.prepend(style);

  // Elements marked data-mw-dismiss (kit::toast) remove themselves when clicked.
  document.addEventListener('click', (e) => {
    const el = e.target.closest && e.target.closest('[data-mw-dismiss]');
    if (el) el.remove();
  });

  // Restore shared session state once, before any mount.
  restoreSession(mod);

  const mounts = new Map();  // root id -> apply(result)
  const pending = new Set();
  mod.onInvalidate((rootId) => {
    // Coalesce invalidations and render outside the C++ call that raised them.
    if (pending.has(rootId)) return;
    pending.add(rootId);
    queueMicrotask(() => {
      pending.delete(rootId);
      const m = mounts.get(rootId);
      if (m) {
        m(mod.refresh(rootId));
        if (m.page) scheduleSave(mod, m.page, rootId);
      }
    });
  });

  return {
    mount(host, page, params = {}) {
      return mount(mod, mounts, host, page, params);
    },
  };
}

function mount(mod, mounts, host, page, params) {
  const persist = params.persist !== false;
  const rootId = `${host.id || 'mw'}-ui${++mountCount}`;
  const apply = (result) => {
    if (result.error) return showError(result.error);
    if (result.redirect) return void (location.href = result.redirect);
    swapOutOfBand(result.html);
    notifyCanvases();
    if (persist) scheduleSave(mod, page, rootId);
  };

  // Canvas pixels are not HTML: when a swap replaces a <canvas> element, the
  // module must redraw on the new element. Report each element once.
  const seenCanvases = new Map();  // canvas id -> element currently in the DOM
  const notifyCanvases = () => {
    for (const el of host.querySelectorAll('canvas[data-mw-canvas]')) {
      if (seenCanvases.get(el.id) === el) continue;
      seenCanvases.set(el.id, el);
      const r = mod.canvasAttached?.(rootId, el.id);
      if (r?.error) showError(r.error);
    }
  };

  // Restore persisted page state before the first render, so the view sees it.
  if (persist) restoreState(mod, page, rootId);

  const first = mod.mount(page, rootId, params);
  if (first.error) {
    showError(first.error);
    throw new Error(first.error);
  }
  host.innerHTML = first.html;
  notifyCanvases();
  const entry = Object.assign(apply, { page });
  mounts.set(rootId, entry);
  if (persist) scheduleSave(mod, page, rootId);

  const fire = (elt) => {
    const question = elt.getAttribute('hx-confirm');
    if (question && !window.confirm(question)) return;
    // Widgets fire to "mw:<root>/<widget id>" via hx-post, hx-get, or hx-delete.
    const url = elt.getAttribute('hx-post') || elt.getAttribute('hx-get') || elt.getAttribute('hx-delete');
    const target = url.split('/').pop();
    apply(mod.event(rootId, target, collectValues(document.getElementById(rootId))));
  };

  const lastValue = new WeakMap();
  const timers = new WeakMap();
  const onEvent = (e) => {
    const elt = e.target.closest?.('[hx-post],[hx-get],[hx-delete]');
    if (!elt || !host.contains(elt)) return;
    for (const t of parseTriggers(elt)) {
      if (t.event !== e.type || (t.key && e.key !== t.key)) continue;
      if (t.changed) {
        const prev = lastValue.has(elt) ? lastValue.get(elt) : elt.defaultValue;
        if (prev === elt.value) continue;
        lastValue.set(elt, elt.value);
      }
      if (elt.tagName === 'A') e.preventDefault();
      if (t.delay) {
        clearTimeout(timers.get(elt));
        timers.set(elt, setTimeout(() => fire(elt), t.delay));
      } else {
        fire(elt);
      }
      return;
    }
  };
  const types = ['click', 'change', 'keyup', 'input'];
  for (const type of types) host.addEventListener(type, onEvent);

  return {
    rootId,
    unmount() {
      for (const type of types) host.removeEventListener(type, onEvent);
      clearTimeout(saveTimers.get(rootId));
      saveTimers.delete(rootId);
      mounts.delete(rootId);
      mod.unmount(rootId);
      seenCanvases.clear();
      host.innerHTML = '';
    },
  };
}

// Same rules as a form submission: named, enabled controls; checkboxes and
// radios only when checked. Later controls win, as on the server.
function collectValues(root) {
  const values = {};
  if (!root) return values;
  for (const el of root.querySelectorAll('input[name], select[name], textarea[name]')) {
    if (el.disabled) continue;
    if ((el.type === 'checkbox' || el.type === 'radio') && !el.checked) continue;
    values[el.name] = el.value;
  }
  return values;
}

// Supports "event", "event[key=='Enter']", and the "changed" / "delay:Nms" modifiers.
function parseTriggers(elt) {
  const spec = elt.getAttribute('hx-trigger');
  if (!spec) return [{ event: /^(INPUT|SELECT|TEXTAREA)$/.test(elt.tagName) ? 'change' : 'click' }];
  return spec.split(',').map((part) => {
    const [head, ...modifiers] = part.trim().split(/\s+/);
    const m = head.match(/^(\w+)(?:\[key=='([^']+)'\])?$/);
    if (!m) console.warn('mywicked: unsupported hx-trigger', head);
    const t = { event: m ? m[1] : head, key: m?.[2] };
    for (const modifier of modifiers) {
      if (modifier === 'changed') t.changed = true;
      const delay = modifier.match(/^delay:(\d+)ms$/);
      if (delay) t.delay = Number(delay[1]);
    }
    return t;
  });
}

function swapOutOfBand(html) {
  // Replacing an element drops focus; put it back on the element with the same id.
  const active = document.activeElement;
  const focus = active?.id ? { id: active.id, start: active.selectionStart, end: active.selectionEnd } : null;

  const tpl = document.createElement('template');
  tpl.innerHTML = html;
  for (const el of [...tpl.content.children]) {
    if (!el.hasAttribute('hx-swap-oob')) continue;
    el.removeAttribute('hx-swap-oob');
    document.getElementById(el.id)?.replaceWith(el);
  }

  if (focus && !active.isConnected) {
    const el = document.getElementById(focus.id);
    if (!el) return;
    el.focus();
    try {
      if (focus.start != null) el.setSelectionRange(focus.start, focus.end);
    } catch {
      // Not a text control.
    }
  }
}

function showError(message) {
  console.error('mywicked:', message);
  let box = document.getElementById('mw-error');
  if (!box) {
    box = document.createElement('pre');
    box.id = 'mw-error';
    box.onclick = () => box.remove();
    document.body.append(box);
  }
  box.textContent = message;
}
