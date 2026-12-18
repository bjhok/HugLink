#pragma once
#include "desktop.h"
#include <atomic>
#include <memory>

namespace hug {
// Single consumer. capture() and destruction run on workers. cancel() never waits for the GPU.
class WindowFrames {
public:
    explicit WindowFrames(bool accelerated);
    ~WindowFrames();
    QImage capture(const Target &target);
    void cancel() { stopped.store(true); }
    static bool nativeAvailable();
private:
    struct Stream;
    std::unique_ptr<Stream> stream;
    std::atomic_bool stopped{false};
    bool gpu;
};
}
