// limegpsng - real-time GPS L1 C/A signal simulator for LimeSDR
// (LimeSuiteNG native API port of LimeGPS).

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <functional>
#include <thread>
#include <vector>

#include "GpssimHost.hpp"
#include "LimeTx.hpp"
#include "Options.hpp"
#include "SampleFifo.hpp"

namespace {

constexpr double TX_FREQUENCY = 1575.42e6;
constexpr std::size_t FIFO_LENGTH = 2 * NUM_IQ_SAMPLES; // 0.2 s
// Multiple of the TX packet size on both gateware types: 1360 samples (I12,
// fixed 4096-byte FT601 packets) and 256 samples (configurable packet size),
// so no Transmit() call leaves a partial packet behind.
constexpr uint32_t SAMPLES_PER_BUFFER = 43520;

std::atomic<bool> g_signalStop{ false };

void onSignal(int)
{
    g_signalStop.store(true);
}

void installSignalHandlers()
{
    struct sigaction sa;
    std::memset(&sa, 0, sizeof(sa));
    sa.sa_handler = onSignal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
}

void txWorker(LimeTx& tx, SampleFifo& fifo, std::atomic<bool>& txError, std::atomic<bool>& txDone)
{
    std::vector<int16_t> buf(2 * SAMPLES_PER_BUFFER);
    for (;;)
    {
        const std::size_t n = fifo.read(buf.data(), SAMPLES_PER_BUFFER);
        if (n == 0 || fifo.stopRequested())
            break;
        const uint32_t sent = tx.transmit(buf.data(), static_cast<uint32_t>(n));
        if (sent != n)
        {
            std::fprintf(stderr, "\nERROR: TX send incomplete (%u of %zu samples).\n", sent, n);
            txError.store(true);
            break;
        }
        if (n < SAMPLES_PER_BUFFER)
            break; // generator finished, FIFO drained
    }
    txDone.store(true);
}

void printStatus(LimeTx& tx, SampleFifo& fifo, const char* prefix)
{
    lime::StreamStats st;
    if (!tx.streamStatus(st))
        return;
    std::printf("%sFIFO %5.1f%%, FIFO underruns %llu, stream underrun %u, loss %u, late %u, %.2f MB/s\n",
        prefix,
        100.0 * static_cast<double>(fifo.fill()) / static_cast<double>(fifo.capacity()),
        static_cast<unsigned long long>(fifo.underruns()),
        st.underrun,
        st.loss,
        st.late,
        st.dataRate_Bps / 1e6);
    std::fflush(stdout);
}

// Run the generator against the radio. Returns the process exit code.
// The generator has been started and is ready (see main).
int runTransmitter(LimeTx& tx, SampleFifo& fifo, bool verbose, GeneratorThread& gen)
{
    auto shutdownGenerator = [&] {
        gen.requestStop();
        fifo.requestStop();
        gen.join();
    };
    auto genFailed = [&] { return gen.done() && gen.result() != 0; };

    // Start the stream only once the FIFO is full (or the generator ended),
    // so TX does not underrun at start-up.
    while (fifo.fill() < fifo.capacity() && !gen.done() && !g_signalStop.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(10));

    if (g_signalStop.load())
    {
        std::printf("\nStopping...\n");
        shutdownGenerator();
        return 0;
    }
    if (genFailed())
    {
        shutdownGenerator();
        return 1;
    }
    if (!tx.startStream())
    {
        shutdownGenerator();
        return 1;
    }

    std::atomic<bool> txError{ false };
    std::atomic<bool> txDone{ false };
    std::thread txThread(txWorker, std::ref(tx), std::ref(fifo), std::ref(txError), std::ref(txDone));

    auto lastStatus = std::chrono::steady_clock::now();
    while (!g_signalStop.load() && !txDone.load())
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        const auto now = std::chrono::steady_clock::now();
        if (verbose && now - lastStatus >= std::chrono::seconds(1))
        {
            printStatus(tx, fifo, "\n");
            lastStatus = now;
        }
    }

    if (g_signalStop.load())
        std::printf("\nStopping...\n");

    shutdownGenerator();
    txThread.join();

    printStatus(tx, fifo, "\nSummary: ");
    return (txError.load() || genFailed()) ? 1 : 0;
}

} // namespace

int main(int argc, char** argv)
{
    Options opt;
    const int rc = parseOptions(argc, argv, opt, OptionSet::Full);
    if (rc >= 0)
        return rc;

    opt.tx.frequency = TX_FREQUENCY;
    opt.tx.sampleRate = GPSSIM_SAMPLE_RATE;

    LimeTx::installLogHandler(opt.verbose);

    if (opt.list)
        return LimeTx::listDevices();

    installSignalHandlers();

    // Start the generator before touching the device, so errors in the
    // navigation, motion or time inputs are reported without opening it.
    // gen.ready() is set when the first block is produced.
    SampleFifo fifo(FIFO_LENGTH);
    GeneratorThread gen(fifo, opt.gen);
    gen.start();
    auto stopGenerator = [&] {
        gen.requestStop();
        fifo.requestStop();
        gen.join();
    };
    // Wait until the FIFO is full (the generator then blocks and stops
    // printing) or the generator has ended.
    while (fifo.fill() < fifo.capacity() && !gen.done() && !g_signalStop.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (gen.ready())
        std::printf("\n"); // end the generator's progress line
    if (g_signalStop.load())
    {
        std::printf("\nStopping...\n");
        stopGenerator();
        std::printf("Done.\n");
        return 0;
    }
    if (!gen.ready())
    {
        // Ended before producing samples: input error (already reported).
        stopGenerator();
        return gen.result() != 0 ? 1 : 0;
    }

    LimeTx tx;
    if (!tx.open(opt.tx))
    {
        stopGenerator();
        return 1;
    }
    if (g_signalStop.load())
    {
        std::printf("\nStopping...\n");
        stopGenerator();
        tx.close();
        std::printf("Done.\n");
        return 0;
    }

    const int exitCode = runTransmitter(tx, fifo, opt.verbose, gen);

    tx.close();
    std::printf("Done.\n");
    return exitCode;
}
