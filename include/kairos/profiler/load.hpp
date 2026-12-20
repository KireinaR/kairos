#pragma once
#include <atomic>
#include <cstdint>
#include <cstddef>
#include <string>
#include <thread>

namespace kairos {

// What kind of work the load does.
//   Compute: long chains of multiply-adds in registers. The SMs stay busy and
//            memory is almost unused (like LLM prefill).
//   Memory:  copies a buffer much larger than the L2 cache. The GPU mostly
//            waits for memory (like LLM decode).
enum class LoadKind { Compute, Memory };

inline const char* load_name(LoadKind k) { return k == LoadKind::Compute ? "compute" : "memory"; }

// A steady GPU load that runs on a background thread from the constructor
// until stop() or the destructor. Each kernel launch is short, so stop() takes
// effect quickly.
class GpuLoad {
public:
    // Allocates the GPU memory and starts the thread.
    // Throws kairos::Error if CUDA fails (no GPU, no driver, no memory).
    explicit GpuLoad(LoadKind kind, int device = 0);

    // Stops the load, waits for the thread, frees the memory.
    ~GpuLoad();

    GpuLoad(const GpuLoad&) = delete;
    GpuLoad& operator=(const GpuLoad&) = delete;

    // Ask the load to stop and wait until it has. Safe to call twice.
    void stop();

    // Number of kernel launches that finished. The same work per launch, so
    // energy / launches = energy per unit of work.
    std::uint64_t launches() const { return launches_.load(); }

    // The CUDA error that stopped the thread, or "" if there was none.
    std::string error() const;

    // Launches queued before each wait. Measured at start, so one batch is
    // about 10 ms of GPU work: the GPU never waits for the CPU between launches.
    int batch() const { return batch_; }

private:
    void run();     // the thread's loop
    void launch();  // one kernel launch, no wait

    LoadKind kind_;
    int device_;
    void* a_ = nullptr;  // GPU buffers (device pointers)
    void* b_ = nullptr;
    std::size_t elems_ = 0;  // floats per buffer
    int blocks_ = 0;
    int threads_ = 0;
    int batch_ = 1;

    std::atomic<bool> stop_{false};
    std::atomic<std::uint64_t> launches_{0};
    std::string error_;  // written by the thread before it ends
    std::thread thread_;
};

}  // namespace kairos