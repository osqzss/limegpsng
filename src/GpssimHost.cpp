#include "GpssimHost.hpp"

#include <cstdio>
#include <exception>

extern "C" {

void gpssim_host_ready(gpssim_host_t* h)
{
    h->ready.store(true);
}

int gpssim_host_wait_space(gpssim_host_t* h, size_t n)
{
    if (h->stop.load())
        return 1;
    return h->fifo->waitSpace(n) ? 0 : 1;
}

void gpssim_host_push(gpssim_host_t* h, const short* iq, size_t n)
{
    static_assert(sizeof(short) == sizeof(int16_t), "short must be 16 bits");
    // No exception may propagate into the C generator code.
    try
    {
        h->fifo->push(reinterpret_cast<const int16_t*>(iq), n);
    } catch (const std::exception& e)
    {
        std::fprintf(stderr, "\nERROR: FIFO: %s\n", e.what());
        h->stop.store(true);
    }
}

int gpssim_host_stop_requested(gpssim_host_t* h)
{
    return (h->stop.load() || h->fifo->stopRequested()) ? 1 : 0;
}

} // extern "C"

GeneratorThread::GeneratorThread(SampleFifo& fifo, const gpssim_opt_t& opt)
    : opt_(opt)
{
    host_.fifo = &fifo;
}

GeneratorThread::~GeneratorThread()
{
    if (thread_.joinable())
    {
        requestStop();
        host_.fifo->requestStop();
        thread_.join();
    }
}

void GeneratorThread::start()
{
    thread_ = std::thread([this] {
        int rc;
        try
        {
            rc = gpssim_run(&opt_, &host_);
        } catch (const std::exception& e)
        {
            std::fprintf(stderr, "\nERROR: Generator: %s\n", e.what());
            rc = -1;
        }
        host_.result.store(rc);
        // Let the consumer drain what is left, then see the end.
        host_.fifo->markFinished();
        host_.done.store(true);
    });
}

void GeneratorThread::join()
{
    if (thread_.joinable())
        thread_.join();
}
