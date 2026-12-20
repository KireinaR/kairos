#include "kairos/profiler/load.hpp"
#include "kairos/common/error.hpp"

#include <cuda_runtime.h>

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace kairos {

namespace {

void check(cudaError_t e, const char* what) {
    if (e != cudaSuccess)
        throw Error(Code::LoadCuda, std::string("CUDA failed in the GPU load: ") + what,
                    std::string(cudaGetErrorName(e)) + " (" + cudaGetErrorString(e) + ")");
}

// Work per thread in one compute launch
constexpr int kComputeIters = 4096;

// Four independent chains of multiply-adds, all in registers. Independent
// chains let the SM run them in parallel, so it stays busy.
__global__ void compute_kernel(float* out, float seed) {
    float a = seed + threadIdx.x, b = a + 1.0f, c = a + 2.0f, d = a + 3.0f;
#pragma unroll 16
    for(int i = 0; i < kComputeIters; ++i) {
        a = fmaf(a, 0.9999f, 0.0001f);
        b = fmaf(b, 0.9999f, 0.0001f);
        c = fmaf(c, 0.9999f, 0.0001f);
        d = fmaf(d, 0.9999f, 0.0001f);
    }

    if (a + b + c + d == 12345.678f) out[0] = a;
}

// Copies a into b. Each thread handles every (all threads)-th element, so any
// grid size covers the whole buffer.
__global__ void copy_kernel(const float* __restrict__ a, float* __restrict__ b, std::size_t n) {
    const std::size_t stride = static_cast<std::size_t>(gridDim.x) * blockDim.x;
    for(std::size_t i = static_cast<size_t>(blockIdx.x) * blockDim.x + threadIdx.x; i < n; i += stride) {
        b[i] = a[i];
    }
}

} //namespace

GpuLoad::GpuLoad(LoadKind kind, int device) : kind_(kind), device_(device) {
    try {
        check(cudaSetDevice(device_), "cudaSetDevice");
        cudaDeviceProp p{};
        check(cudaGetDeviceProperties(&p, device_), "cudaGetDeviceProperties");

        //enough blocks to fill every SM once
        threads_ = 256;
        blocks_ = p.multiProcessorCount * std::max(1, p.maxThreadsPerMultiProcessor / threads_);

        if(kind_ == LoadKind::Memory) {
            // 32 x the L2 cache, so nearly every read comes from DRAM, not the
            // cache. At least 64 MiB if the GPU reports no L2. At most a quarter
            // of the free memory, so other programs keep theirs.
            std::size_t free_b = 0, total_b = 0;
            check(cudaMemGetInfo(&free_b, &total_b), "cudaMemGetInfo");
            std::size_t bytes = std::max<std::size_t>(std::size_t(p.l2CacheSize) * 32, 64u << 20);
            bytes = std::min(bytes, free_b / 4);
            elems_ = bytes / sizeof(float);
            if(elems_ == 0)
                throw Error(Code::LoadMemory, "cannot start the memory load",
                            "not enough free GPU memory", "close other programs that use the GPU");

            check(cudaMalloc(&a_, elems_ * sizeof(float)), "cudaMalloc");
            check(cudaMalloc(&b_, elems_ * sizeof(float)), "cudaMalloc");
            check(cudaMemset(a_, 0, elems_ * sizeof(float)), "cudaMemset");
        } else {
            elems_ = 1;
            check(cudaMalloc(&a_, sizeof(float)), "cudaMalloc");
        }
    } catch(...) {
        cudaFree(a_);
        cudaFree(b_);
        throw;
    }
    thread_ = std::thread(&GpuLoad::run, this);
}

void GpuLoad::run() {
    try {
        // The current GPU is set per thread, so set it again here.
        check(cudaSetDevice(device_), "cudaSetDevice");
        while(!stop_.load()) {
            if(kind_ == LoadKind::Compute)
                compute_kernel<<<blocks_, threads_>>>(static_cast<float*>(a_), 1.0f);
            else
                copy_kernel<<<blocks_, threads_>>>(static_cast<const float*>(a_), static_cast<float*>(b_), elems_);
            
            check(cudaGetLastError(), "kernel launch");
            check(cudaDeviceSynchronize(), "kernel");
            launches_.fetch_add(1);
        }
    } catch(const Error& e) {
        error_ = std::string(e.what()) + ": " + e.cause();
    } catch(const std::exception& e) {
        error_ = e.what();
    }
}

void GpuLoad::stop() {
    stop_.store(true);
    if (thread_.joinable()) thread_.join();
}

std::string GpuLoad::error() const { return error_; }

GpuLoad::~GpuLoad() {
    stop();
    cudaFree(a_);
    cudaFree(b_);
}

}