#pragma once
// Layer 2 WebAssembly host: runs pages inside the browser, driven by web/mw.js.
//
//   int main() {
//       mw::wasm::host().mount<Counter>("counter", counter_view);
//   }
//
//   // in the website:
//   import createApp from './app.js';      // Emscripten output
//   import { load } from './mw.js';
//   const mw = await load(createApp);
//   mw.mount(document.querySelector('#counter'), 'counter');
//
// One Session is shared by every UI mounted in the document. Events are
// handled synchronously; Page::invalidate() schedules a re-render.

#include "mw/page.hpp"

namespace mw::wasm {

class Host : public PageRegistry {};

Host& host();

}  // namespace mw::wasm
