#include "SampleFifo.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>

SampleFifo::SampleFifo(std::size_t capacity)
    : capacity_(capacity)
    , buf_(2 * capacity)
{
    if (capacity == 0)
        throw std::invalid_argument("SampleFifo capacity must be > 0");
}

bool SampleFifo::waitSpace(std::size_t n)
{
    if (n > capacity_)
        throw std::invalid_argument("SampleFifo::waitSpace: n exceeds capacity");

    std::unique_lock<std::mutex> lock(mtx_);
    spaceCv_.wait(lock, [&] { return stop_ || capacity_ - count_ >= n; });
    return !stop_;
}

void SampleFifo::push(const int16_t* iq, std::size_t n)
{
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (stop_)
            return;
        if (n > capacity_ - count_)
            throw std::logic_error("SampleFifo::push: not enough space");

        const std::size_t first = std::min(n, capacity_ - head_);
        std::memcpy(&buf_[2 * head_], iq, first * 2 * sizeof(int16_t));
        if (n > first)
            std::memcpy(&buf_[0], iq + 2 * first, (n - first) * 2 * sizeof(int16_t));

        head_ = (head_ + n) % capacity_;
        count_ += n;
    }
    dataCv_.notify_one();
}

void SampleFifo::markFinished()
{
    {
        std::lock_guard<std::mutex> lock(mtx_);
        finished_ = true;
    }
    dataCv_.notify_all();
}

std::size_t SampleFifo::read(int16_t* dst, std::size_t n)
{
    std::size_t done = 0;
    std::unique_lock<std::mutex> lock(mtx_);

    while (done < n)
    {
        if (count_ == 0)
        {
            if (stop_ || finished_)
                break;
            if (started_)
                ++underruns_;
            dataCv_.wait(lock, [&] { return stop_ || finished_ || count_ > 0; });
            continue;
        }

        const std::size_t want = std::min(n - done, count_);
        const std::size_t first = std::min(want, capacity_ - tail_);
        std::memcpy(dst + 2 * done, &buf_[2 * tail_], first * 2 * sizeof(int16_t));
        if (want > first)
            std::memcpy(dst + 2 * (done + first), &buf_[0], (want - first) * 2 * sizeof(int16_t));

        tail_ = (tail_ + want) % capacity_;
        count_ -= want;
        done += want;
        started_ = true;

        // Wake the producer while we may still wait for more data.
        lock.unlock();
        spaceCv_.notify_one();
        lock.lock();
    }
    return done;
}

void SampleFifo::requestStop()
{
    {
        std::lock_guard<std::mutex> lock(mtx_);
        stop_ = true;
    }
    spaceCv_.notify_all();
    dataCv_.notify_all();
}

bool SampleFifo::stopRequested() const
{
    std::lock_guard<std::mutex> lock(mtx_);
    return stop_;
}

uint64_t SampleFifo::underruns() const
{
    std::lock_guard<std::mutex> lock(mtx_);
    return underruns_;
}

std::size_t SampleFifo::fill() const
{
    std::lock_guard<std::mutex> lock(mtx_);
    return count_;
}
