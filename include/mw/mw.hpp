#pragma once
// mywicked: server-side UI in three layers.
//   mw/html.hpp  Layer 0  HTML tree + htmx attributes
//   mw/ui.hpp    Layer 1  immediate-mode components, regions, widget state
//   mw/app.hpp   Layer 2  pages, sessions, HTTP

#include "mw/app.hpp"
#include "mw/html.hpp"
#include "mw/ui.hpp"
