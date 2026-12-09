// LimeTx - LimeSuiteNG device and TX stream wrapper.

#ifndef LIMEGPSNG_LIMETX_HPP
#define LIMEGPSNG_LIMETX_HPP

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector> // limesuiteng/StreamConfig.h uses std::vector without including it

#include <limesuiteng/RFStream.h>
#include <limesuiteng/StreamConfig.h>
#include <limesuiteng/complex.h>

namespace lime {
class SDRDevice;
} // namespace lime

struct LimeTxConfig {
    std::string deviceFilter; // empty = the only device found
    uint8_t channel = 0;
    std::string txPath; // empty = measured board default (see defaultTxPath)
    double frequency = 1575.42e6;
    double sampleRate = 2.5e6;
    uint8_t oversample = 0; // 0 = library default (32x at 2.5 MS/s); 1 is
                            // rejected on the Mini, 2 measured within 1 dB
    double lpf = 5e6; // TX LPF bandwidth, lowest value the LMS7002M accepts
    double gainNorm = 0.1; // -a, mapped over the descriptor gain range
    std::optional<double> gainDb; // --gain-db, overrides gainNorm
    bool verbose = false;
};

class LimeTx
{
  public:
    LimeTx() = default;
    ~LimeTx();

    LimeTx(const LimeTx&) = delete;
    LimeTx& operator=(const LimeTx&) = delete;

    // Print all devices with their TX paths and gain ranges. Returns the
    // process exit code.
    static int listDevices();

    // Install a LimeSuiteNG log handler (call once, before open()).
    static void installLogHandler(bool verbose);

    // Find and open the device, configure the TX channel. Prints the reason
    // on failure.
    bool open(const LimeTxConfig& cfg);

    bool startStream();

    // Blocking send of n samples (interleaved int16 I/Q, 12-bit range).
    // Returns the number of samples accepted.
    uint32_t transmit(const int16_t* iq, uint32_t n);

    bool streamStatus(lime::StreamStats& tx);

    // Stop the stream, disable the TX channel, release the device. Safe to
    // call more than once.
    void close();

  private:
    bool configure();

    LimeTxConfig cfg_;
    lime::SDRDevice* dev_ = nullptr;
    std::unique_ptr<lime::RFStream> stream_;
    bool streaming_ = false;
    uint8_t pathIndex_ = 0;
    uint64_t txTimestamp_ = 0; // samples sent, for StreamMeta continuity
};

#endif
