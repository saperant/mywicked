#pragma once
// mywicked: C++ UI in three layers, hosted on a server or in WebAssembly.
//   mw/html.hpp  Layer 0  HTML tree + htmx attributes
//   mw/ui.hpp    Layer 1  immediate-mode components, regions, widget state
//   mw/page.hpp  Layer 2  pages, sessions, PageRuntime (host-neutral)
//
// Hosts are included separately:
//   mw/app.hpp   HTTP server + htmx
//   mw/wasm.hpp  WebAssembly + web/mw.js

#include "mw/html.hpp"
#include "mw/page.hpp"
#include "mw/ui.hpp"
