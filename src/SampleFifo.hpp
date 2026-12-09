// SampleFifo - ring buffer of interleaved int16 I/Q samples between the
// generator thread (producer) and the TX thread (consumer).
//
// All index and count updates happen while holding the mutex.

#ifndef LIMEGPSNG_SAMPLEFIFO_HPP
#define LIMEGPSNG_SAMPLEFIFO_HPP

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

class SampleFifo
{
  public:
    // capacity is in complex samples (one sample = I and Q).
    explicit SampleFifo(std::size_t capacity);

    SampleFifo(const SampleFifo&) = delete;
    SampleFifo& operator=(const SampleFifo&) = delete;

    std::size_t capacity() const { return capacity_; }

    // Producer: block until n samples fit. Returns false if stop was requested.
    bool waitSpace(std::size_t n);

    // Producer: copy n interleaved I/Q samples (2*n int16 values) and wake the
    // consumer. Call waitSpace(n) first; n must not exceed the free space.
    void push(const int16_t* iq, std::size_t n);

    // Producer: no more samples will be pushed. The consumer drains what is
    // left, then read() returns short.
    void markFinished();

    // Consumer: fill dst with n interleaved I/Q samples (2*n int16 values).
    // Blocks until n samples are read, stop is requested, or the producer has
    // finished and the FIFO is empty. Returns the number of samples read.
    std::size_t read(int16_t* dst, std::size_t n);

    // Wake both sides; waitSpace() returns false and read() returns early.
    void requestStop();

    bool stopRequested() const;

    // Number of times read() had to wait for data after the first sample was
    // delivered (consumer was faster than producer).
    uint64_t underruns() const;

    std::size_t fill() const;

  private:
    const std::size_t capacity_;
    std::vector<int16_t> buf_;
    std::size_t head_ = 0; // next write position (samples)
    std::size_t tail_ = 0; // next read position (samples)
    std::size_t count_ = 0; // samples stored

    bool stop_ = false;
    bool finished_ = false;
    bool started_ = false;
    uint64_t underruns_ = 0;

    mutable std::mutex mtx_;
    std::condition_variable spaceCv_;
    std::condition_variable dataCv_;
};

#endif
