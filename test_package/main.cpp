// Starts a server on a free port and stops it: proves the package links and runs.
#include <mw/app.hpp>

#include <iostream>

struct Counter {
    int count = 0;
};

int main() {
    mw::Application app;
    app.mount<Counter>("/", [](mw::Ui& ui, Counter& c) {
        ui.textf("Count: {}", c.count);
        if (ui.button("+")) ++c.count;
    });
    int port = app.start("127.0.0.1", 0);
    std::cout << "mywicked package works (served on port " << port << ")\n";
    app.stop();
    return port > 0 ? 0 : 1;
}
