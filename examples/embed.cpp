// Embedding mywicked in a program that already has its own main loop.
//
// The "existing program" here is a small control loop: a heater that drifts toward a
// setpoint. mywicked runs beside it on a background thread (Application::start), the
// browser sees live readings (Application::invalidate pushes them), and the setpoint and
// on/off switch are controlled from the page. The loop itself is untouched.
//
//   ./build/embed [port] [seconds]   # default 8080, run until killed
//   open http://127.0.0.1:8080
#include "mw/app.hpp"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <thread>

// Your program's state. Views run on server threads, so share it under a mutex.
struct Heater {
    std::mutex mtx;
    bool enabled = true;
    int setpoint = 60;  // °C
    double temperature = 20.0;
    long long ticks = 0;
};

Heater heater;

struct View {};  // no per-tab state: every tab shows the same heater

void heater_view(mw::Ui& ui, View&) {
    std::lock_guard lock(heater.mtx);
    ui.region("readings", [&] {
        ui.textf("Temperature: {:.1f} °C · setpoint {} °C · {}", heater.temperature, heater.setpoint,
                 heater.enabled ? "heating" : "off");
        ui.textf("Control loop ticks: {}", heater.ticks);
    });
    ui.input_number("Setpoint (°C)", heater.setpoint, {.min = 20, .max = 120, .post_on_change = true});
    ui.checkbox("Enabled", heater.enabled);
}

int main(int argc, char** argv) {
    int port = argc > 1 ? std::atoi(argv[1]) : 8080;
    int seconds = argc > 2 ? std::atoi(argv[2]) : 0;

    mw::Application app;
    app.mount<View>("/", heater_view, "Heater");
    int bound = app.start("127.0.0.1", port);  // returns at once; serves in the background
    std::cout << "heater UI on http://127.0.0.1:" << bound << std::endl;

    // The program's own loop, unchanged apart from one invalidate() call.
    auto until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    for (long long tick = 1; seconds == 0 || std::chrono::steady_clock::now() < until; ++tick) {
        {
            std::lock_guard lock(heater.mtx);
            double target = heater.enabled ? heater.setpoint : 20.0;
            heater.temperature += (target - heater.temperature) * 0.05;
            heater.ticks = tick;
        }
        if (tick % 5 == 0) app.invalidate();  // push fresh readings twice a second
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    app.stop();
}
