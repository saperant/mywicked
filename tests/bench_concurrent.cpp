// Simple lock-contention benchmark: fast page latency while slow page holds its lock.
// Usage: ./bench_concurrent
#include <chrono>
#include <cstdio>
#include <thread>
#include <atomic>
#include <mutex>

using namespace std::chrono;
static double now_ms() { return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count(); }

static void run(bool page_level) {
    std::mutex slow_mtx, fast_mtx, session_mtx;
    std::atomic<bool> stop{false};
    std::thread slow([&] {
        while (!stop) {
            std::lock_guard l(page_level ? slow_mtx : session_mtx);
            auto t0 = steady_clock::now();
            while (duration<double, std::milli>(steady_clock::now() - t0).count() < 20.0) {}
        }
    });
    double total = 0, maxw = 0; int n = 0;
    auto deadline = steady_clock::now() + milliseconds(400);
    while (steady_clock::now() < deadline) {
        auto t0 = now_ms();
        { std::lock_guard l(page_level ? fast_mtx : session_mtx); }
        double w = now_ms() - t0;
        total += w; ++n; if (w > maxw) maxw = w;
        std::this_thread::sleep_for(microseconds(100));
    }
    stop = true;
    slow.join();
    std::printf("%s: %d lock acquisitions, avg wait %.4f ms, max %.4f ms\n",
                page_level ? "NEW (page-level)" : "OLD (session-level)", n, total / n, maxw);
}

int main() {
    run(false);  // OLD
    run(true);   // NEW
    return 0;
}
