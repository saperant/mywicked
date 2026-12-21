// A server page with a 3D view: the controls are ordinary mywicked widgets,
// the cube is drawn in the browser by a WebAssembly module (scene3d_view.cpp)
// that the same binary serves. The server owns every setting and sends them to
// the module as parameters; the module only draws.
//
// With "Cycle color", the program's own thread changes the color and pushes it
// with Application::invalidate(), so server state reaches the 3D view live.
//
// Building needs Emscripten for the WebAssembly half (see docs/wasm-canvas.md):
//   source ~/emsdk/emsdk_env.sh
//   cmake -S . -B build && cmake --build build --target scene3d
//   ./build/scene3d [port] [seconds]   # default 8080, run until killed
#include "mw/app.hpp"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <format>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

struct Scene {
    std::mutex mtx;
    std::string speed = "25";  // range input: % of a turn per second
    std::string color = "#e8743b";
    int size = 100;  // % of the default size
    bool cycle = false;
    int hue = 20;
};

Scene scene;

std::string hue_to_hex(int hue) {
    // HSV with full saturation and value, hue in degrees.
    double h = (hue % 360) / 60.0;
    double x = 1 - std::abs(std::fmod(h, 2) - 1);
    double r = 0, g = 0, b = 0;
    switch (static_cast<int>(h)) {
        case 0: r = 1, g = x; break;
        case 1: r = x, g = 1; break;
        case 2: g = 1, b = x; break;
        case 3: g = x, b = 1; break;
        case 4: r = x, b = 1; break;
        default: r = 1, b = x; break;
    }
    auto c = [](double v) { return static_cast<int>(v * 220 + 20); };
    return std::format("#{:02x}{:02x}{:02x}", c(r), c(g), c(b));
}

struct View {};  // the scene is shared by every tab

void scene_view(mw::Ui& ui, View&) {
    std::lock_guard lock(scene.mtx);
    ui.heading("3D scene");
    // The canvas gets its own region: a parameter change re-sends only this
    // wrapper, and the browser keeps the running canvas inside it.
    ui.region("scene", [&] {
        double speed = std::atof(scene.speed.c_str()) / 100;
        ui.wasm_canvas("cube", "scene3d", 480, 320,
                       {{"speed", std::format("{:.2f}", speed)},
                        {"color", scene.cycle ? hue_to_hex(scene.hue) : scene.color},
                        {"size", std::format("{:.2f}", scene.size / 100.0)}},
                       {.fallback = "This page needs a browser with WebGL2."});
    });
    ui.region("controls", [&] {
        ui.input_text("Speed", scene.speed, {.trigger = "change", .type = "range"});
        ui.select("Color", scene.color,
                  {{"#e8743b", "Orange"}, {"#3b82e8", "Blue"}, {"#3bb273", "Green"}, {"#d6d6d6", "Silver"}});
        ui.input_number("Size (%)", scene.size, {.min = 20, .max = 200, .step = 10, .post_on_change = true});
        ui.checkbox("Cycle color (pushed by the server)", scene.cycle);
    });
#ifndef MW_WASM_MODULE_SCENE3D
    ui.text("This build has no WebAssembly module (Emscripten was not found), so the canvas stays blank.");
#endif
}

int main(int argc, char** argv) {
    int port = argc > 1 ? std::atoi(argv[1]) : 8080;
    int seconds = argc > 2 ? std::atoi(argv[2]) : 0;

    mw::Application app;
    app.mount<View>("/", scene_view, "3D scene");
    int bound = app.start("127.0.0.1", port);
    std::cout << "3D scene on http://127.0.0.1:" << bound << std::endl;

    auto until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (seconds == 0 || std::chrono::steady_clock::now() < until) {
        bool push = false;
        {
            std::lock_guard lock(scene.mtx);
            if (scene.cycle) {
                scene.hue = (scene.hue + 10) % 360;
                push = true;
            }
        }
        if (push) app.invalidate();  // re-renders open pages; only the scene region changes
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    app.stop();
}
