// GpssimHost - host side of gpssim_io.h: connects gpssim_run() to a
// SampleFifo and runs it on its own thread.

#ifndef LIMEGPSNG_GPSSIMHOST_HPP
#define LIMEGPSNG_GPSSIMHOST_HPP

#include <atomic>
#include <thread>

#include "SampleFifo.hpp"
#include "gpssim_io.h"

struct gpssim_host {
    SampleFifo* fifo = nullptr;
    std::atomic<bool> stop{ false };
    std::atomic<bool> ready{ false };
    std::atomic<bool> done{ false };
    std::atomic<int> result{ 0 };
};

class GeneratorThread
{
  public:
    GeneratorThread(SampleFifo& fifo, const gpssim_opt_t& opt);
    ~GeneratorThread();

    GeneratorThread(const GeneratorThread&) = delete;
    GeneratorThread& operator=(const GeneratorThread&) = delete;

    void start();
    // Ask the generator to stop at its next 0.1 s step (also wakes a
    // blocked FIFO write through SampleFifo::requestStop by the caller).
    void requestStop() { host_.stop.store(true); }
    void join();

    bool ready() const { return host_.ready.load(); }
    bool done() const { return host_.done.load(); }
    int result() const { return host_.result.load(); }

  private:
    gpssim_opt_t opt_;
    gpssim_host host_;
    std::thread thread_;
};

#endif
