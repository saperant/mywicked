# Getting started

## Requirements

- A C++20 compiler and CMake ≥ 3.24.
- Server host: nothing else — cpp-httplib is fetched at configure time.
- WebAssembly host: the [Emscripten SDK](https://emscripten.org/docs/getting_started/downloads.html),
  plus Node.js to run the core tests under `ctest`.

## Build and test

```sh
# Server build + demo + tests
cmake -S . -B build && cmake --build build -j
./build/mw_tests          # core tests
./build/demo              # http://127.0.0.1:8080

# WebAssembly build (needs emsdk active: source ~/emsdk/emsdk_env.sh)
emcmake cmake -S . -B build-wasm -DCMAKE_BUILD_TYPE=MinSizeRel && cmake --build build-wasm -j
ctest --test-dir build-wasm                     # core tests under node
python3 -m http.server -d build-wasm/web 8000  # http://127.0.0.1:8000
```

CMake targets: `mw_core` (layers 0–2, no I/O), `mw_server` (HTTP host), `mw_wasm`
(WebAssembly host). The demos and tests are only built when mywicked is the top-level
project; embed it with `add_subdirectory(mywicked)` and link `mw_server` or `mw_wasm`.

## Using mywicked as a package (vcpkg / find_package)

Install once (`vcpkg install mywicked` with a [vcpkg manifest](https://learn.microsoft.com/en/vcpkg/concepts/manifests),
or `cmake --install build --prefix <prefix>`), then in your `CMakeLists.txt`:

```cmake
find_package(mywicked CONFIG REQUIRED)
target_link_libraries(myapp PRIVATE mywicked::server)   # or mywicked::core, mywicked::wasm
```

A `vcpkg.json` manifest is included for dependency management.

## Your first page

A page is a state struct plus a view function. Widgets return what happened to them:

```cpp
#include <mw/mw.hpp>

struct Counter { int count = 0; };

void counter_view(mw::Ui& ui, Counter& c) {
    ui.region("value", [&] { ui.textf("Count: {}", c.count); });
    if (ui.button("+")) ++c.count;
}
```

Server host (`mw/app.hpp`):

```cpp
#include <mw/app.hpp>

int main() {
    mw::Application app;
    app.mount<Counter>("/", counter_view, "Counter");
    app.listen("127.0.0.1", 8080);
}
```

WebAssembly host (`mw/wasm.hpp`) — the same view, compiled to WASM:

```cpp
#include <mw/wasm.hpp>

int main() {
    mw::wasm::host().mount<Counter>("counter", counter_view);
}
```

and in the page:

```html
<script type="module">
  import createApp from './app_wasm.js';   // Emscripten MODULARIZE + EXPORT_ES6 output
  import { load } from './mw.js';
  const mw = await load(createApp);
  mw.mount(document.querySelector('#counter'), 'counter');
</script>
<section id="counter"></section>
```

See [views and widgets](views-and-widgets.md) for the full widget set,
[server host](server-host.md) and [WebAssembly host](wasm-host.md) for each host.
