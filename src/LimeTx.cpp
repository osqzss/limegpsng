#include "LimeTx.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

#include <limesuiteng/DeviceHandle.h>
#include <limesuiteng/DeviceRegistry.h>
#include <limesuiteng/Logger.h>
#include <limesuiteng/RFStream.h>
#include <limesuiteng/SDRConfig.h>
#include <limesuiteng/SDRDescriptor.h>
#include <limesuiteng/SDRDevice.h>

// LimeSuiteNG after v25.1.0 replaced RFStream::StreamTx(..., StreamMeta*,
// timeout) with RFStream::Transmit(..., StreamTxMeta*) declared in
// StreamMeta.h. Detect which API is installed.
#if __has_include(<limesuiteng/StreamMeta.h>)
    #include <limesuiteng/StreamMeta.h>
    #define LIMEGPSNG_TX_API_TRANSMIT 1
#else
    #define LIMEGPSNG_TX_API_TRANSMIT 0
#endif

using lime::eGainTypes;
using lime::OpStatus;
using lime::TRXDir;

static_assert(sizeof(lime::complex12_t) == 2 * sizeof(int16_t), "complex12_t must be two int16 values");
static_assert(std::is_standard_layout<lime::complex12_t>::value, "complex12_t must be standard layout");

namespace {

bool g_logVerbose = false;

const char* levelName(lime::LogLevel lvl)
{
    switch (lvl)
    {
    case lime::LogLevel::Critical:
        return "CRITICAL";
    case lime::LogLevel::Error:
        return "ERROR";
    case lime::LogLevel::Warning:
        return "WARNING";
    case lime::LogLevel::Info:
        return "INFO";
    case lime::LogLevel::Verbose:
        return "VERBOSE";
    case lime::LogLevel::Debug:
        return "DEBUG";
    }
    return "?";
}

void logHandler(const lime::LogLevel lvl, const std::string& msg)
{
    if (lvl > lime::LogLevel::Warning && !g_logVerbose)
        return;
    // LimeSuiteNG always runs the RX side of a stream (for timestamps) and
    // logs its per-second statistics as a warning once its host FIFO
    // overflows, which is expected when only TX is used. Show them only
    // with -v; TX underrun/loss/late are in limegpsng's own status line.
    if (!g_logVerbose && msg.find(" Rx") != std::string::npos && msg.find("MB/s | TS:") != std::string::npos)
        return;
    if (lvl > lime::LogLevel::Info)
        return;
    std::fprintf(stderr, "[LimeSuiteNG %s] %s\n", levelName(lvl), msg.c_str());
}

std::string toLower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool handleMatches(const lime::DeviceHandle& h, const std::string& filter)
{
    if (h.IsEqualIgnoringEmpty(lime::DeviceHandle(filter)))
        return true;
    const std::string f = toLower(filter);
    for (const std::string& field : { h.name, h.serial, h.addr, h.media, h.Serialize() })
    {
        if (!field.empty() && toLower(field).find(f) != std::string::npos)
            return true;
    }
    return false;
}

std::string joinNames(const std::vector<std::string>& names)
{
    std::string out;
    for (std::size_t i = 0; i < names.size(); ++i)
    {
        if (i)
            out += ", ";
        out += names[i];
    }
    return out;
}

void printSoc(const lime::RFSOCDescriptor& soc)
{
    std::printf("    RF chip: %s, channels: %u\n", soc.name.c_str(), static_cast<unsigned>(soc.channelCount));
    std::printf("    Frequency range: %.3f - %.3f MHz\n", soc.frequencyRange.min / 1e6, soc.frequencyRange.max / 1e6);
    std::printf("    Sample rate range: %.3f - %.3f MS/s\n", soc.samplingRateRange.min / 1e6, soc.samplingRateRange.max / 1e6);

    auto pn = soc.pathNames.find(TRXDir::Tx);
    if (pn != soc.pathNames.end())
    {
        std::printf("    TX paths:\n");
        for (std::size_t i = 0; i < pn->second.size(); ++i)
        {
            const std::string& name = pn->second[i];
            std::printf("      [%zu] %s", i, name.c_str());
            auto ar = soc.antennaRange.find(TRXDir::Tx);
            if (ar != soc.antennaRange.end())
            {
                auto r = ar->second.find(name);
                if (r != ar->second.end())
                    std::printf("  (library range %.0f - %.0f MHz)", r->second.min / 1e6, r->second.max / 1e6);
            }
            std::printf("\n");
        }
    }

    auto gr = soc.gainRange.find(TRXDir::Tx);
    if (gr != soc.gainRange.end())
    {
        auto g = gr->second.find(eGainTypes::GENERIC);
        if (g != gr->second.end())
            std::printf("    TX gain range (GENERIC): %.1f - %.1f dB\n", g->second.min, g->second.max);
    }

    auto lr = soc.lowPassFilterRange.find(TRXDir::Tx);
    if (lr != soc.lowPassFilterRange.end())
        std::printf("    TX LPF range: %.3f - %.3f MHz\n", lr->second.min / 1e6, lr->second.max / 1e6);
}

// Measured default TX path for L1, by device name (descriptor name).
// LimeSDR Mini V2, 2026-12-09, same gain, M8T C/N0 at L1: Band2 about 7 dB
// above Band1 (see README). Other boards: not measured, use --path.
std::string defaultTxPath(const std::string& deviceName)
{
    if (deviceName == "LimeSDR-Mini_v2")
        return "Band2";
    return std::string();
}

} // namespace

void LimeTx::installLogHandler(bool verbose)
{
    g_logVerbose = verbose;
    lime::registerLogHandler(lime::LogHandler(logHandler));
}

int LimeTx::listDevices()
{
    const std::vector<lime::DeviceHandle> handles = lime::DeviceRegistry::enumerate();
    if (handles.empty())
    {
        std::printf("No devices found.\n");
        return 1;
    }

    for (std::size_t i = 0; i < handles.size(); ++i)
    {
        const lime::DeviceHandle& h = handles[i];
        std::printf("Device %zu: %s\n", i, h.Serialize().c_str());

        lime::SDRDevice* dev = lime::DeviceRegistry::makeDevice(h);
        if (!dev)
        {
            std::printf("    (could not open: %s)\n", lime::GetLastErrorMessageCString());
            continue;
        }
        const lime::SDRDescriptor& d = dev->GetDescriptor();
        std::printf("    Name: %s, serial: 0x%llx\n", d.name.c_str(), static_cast<unsigned long long>(d.serialNumber));
        std::printf("    HW %s, FW %s, GW %s.%s\n",
            d.hardwareVersion.c_str(),
            d.firmwareVersion.c_str(),
            d.gatewareVersion.c_str(),
            d.gatewareRevision.c_str());
        for (const lime::RFSOCDescriptor& soc : d.rfSOC)
            printSoc(soc);
        lime::DeviceRegistry::freeDevice(dev);
    }
    return 0;
}

LimeTx::~LimeTx()
{
    close();
}

bool LimeTx::open(const LimeTxConfig& cfg)
{
    cfg_ = cfg;

    const std::vector<lime::DeviceHandle> handles = lime::DeviceRegistry::enumerate();
    if (handles.empty())
    {
        std::fprintf(stderr, "ERROR: No LimeSDR device found.\n");
        return false;
    }

    std::vector<lime::DeviceHandle> matches;
    for (const lime::DeviceHandle& h : handles)
    {
        if (cfg_.deviceFilter.empty() || handleMatches(h, cfg_.deviceFilter))
            matches.push_back(h);
    }

    if (matches.empty())
    {
        std::fprintf(stderr, "ERROR: No device matches \"%s\". Found:\n", cfg_.deviceFilter.c_str());
        for (const lime::DeviceHandle& h : handles)
            std::fprintf(stderr, "    %s\n", h.Serialize().c_str());
        return false;
    }
    if (matches.size() > 1)
    {
        std::fprintf(stderr, "ERROR: %s; select one with --device:\n",
            cfg_.deviceFilter.empty() ? "More than one device found" : "Device filter is ambiguous");
        for (const lime::DeviceHandle& h : matches)
            std::fprintf(stderr, "    %s\n", h.Serialize().c_str());
        return false;
    }

    std::printf("Opening device: %s\n", matches[0].Serialize().c_str());
    dev_ = lime::DeviceRegistry::makeDevice(matches[0]);
    if (!dev_)
    {
        std::fprintf(stderr, "ERROR: Failed to open device: %s\n", lime::GetLastErrorMessageCString());
        return false;
    }
    dev_->SetMessageLogCallback(logHandler);

    const lime::SDRDescriptor& d = dev_->GetDescriptor();
    std::printf("Device: %s, serial 0x%llx, FW %s, GW %s.%s\n",
        d.name.c_str(),
        static_cast<unsigned long long>(d.serialNumber),
        d.firmwareVersion.c_str(),
        d.gatewareVersion.c_str(),
        d.gatewareRevision.c_str());

    if (dev_->Init() != OpStatus::Success)
    {
        std::fprintf(stderr, "ERROR: Device Init failed: %s\n", lime::GetLastErrorMessageCString());
        close();
        return false;
    }

    if (!configure())
    {
        close();
        return false;
    }
    return true;
}

bool LimeTx::configure()
{
    const lime::SDRDescriptor& d = dev_->GetDescriptor();
    if (d.rfSOC.empty())
    {
        std::fprintf(stderr, "ERROR: Device reports no RF chip.\n");
        return false;
    }
    const lime::RFSOCDescriptor& soc = d.rfSOC[0];

    if (cfg_.channel >= soc.channelCount)
    {
        std::fprintf(stderr,
            "ERROR: Channel %u not available (device has %u).\n",
            static_cast<unsigned>(cfg_.channel),
            static_cast<unsigned>(soc.channelCount));
        return false;
    }

    // TX path
    const std::vector<std::string>& paths = soc.pathNames.at(TRXDir::Tx);
    int pathIdx = -1;
    if (!cfg_.txPath.empty())
    {
        for (std::size_t i = 0; i < paths.size(); ++i)
        {
            if (toLower(paths[i]) == toLower(cfg_.txPath))
                pathIdx = static_cast<int>(i);
        }
        if (pathIdx < 0)
        {
            std::fprintf(stderr,
                "ERROR: Unknown TX path \"%s\". Available: %s\n",
                cfg_.txPath.c_str(),
                joinNames(paths).c_str());
            return false;
        }
    }
    else
    {
        // Default TX path per board, decided by measurement.
        // The library's recommended path ranges are not used: they differ
        // between LimeSuiteNG v25.1.0 and main (Band1/Band2 swapped).
        const std::string def = defaultTxPath(d.name);
        for (std::size_t i = 0; i < paths.size(); ++i)
        {
            if (!def.empty() && toLower(paths[i]) == toLower(def))
                pathIdx = static_cast<int>(i);
        }
        if (pathIdx < 0)
        {
            std::fprintf(stderr,
                "ERROR: No default TX path for \"%s\"; select one with --path (%s).\n",
                d.name.c_str(),
                joinNames(paths).c_str());
            return false;
        }
    }
    pathIndex_ = static_cast<uint8_t>(pathIdx);
    if (cfg_.verbose)
        std::printf("TX paths: %s\n", joinNames(paths).c_str());

    // Gain
    const lime::Range<double> gr = soc.gainRange.at(TRXDir::Tx).at(eGainTypes::GENERIC);
    double gainDb;
    if (cfg_.gainDb)
    {
        gainDb = *cfg_.gainDb;
        if (gainDb < gr.min || gainDb > gr.max)
        {
            std::fprintf(stderr, "ERROR: TX gain %.1f dB out of range [%.1f, %.1f].\n", gainDb, gr.min, gr.max);
            return false;
        }
    }
    else
        gainDb = gr.min + cfg_.gainNorm * (gr.max - gr.min);

    lime::SDRConfig sc;
    lime::ChannelConfig& ch = sc.channel[cfg_.channel];
    ch.rx.enabled = false;
    // Some boards (LimeSDR Mini) set the sample rate from the RX settings
    // even for a TX-only configuration.
    ch.rx.sampleRate = cfg_.sampleRate;
    ch.rx.oversample = cfg_.oversample;
    ch.tx.enabled = true;
    ch.tx.centerFrequency = cfg_.frequency;
    ch.tx.sampleRate = cfg_.sampleRate;
    ch.tx.oversample = cfg_.oversample;
    ch.tx.lpf = cfg_.lpf;
    ch.tx.gain[eGainTypes::GENERIC] = gainDb;
    ch.tx.path = pathIndex_;
    ch.tx.calibrate = lime::CalibrationFlag::DCIQ;

    std::printf("Configuring TX: ch %u, %.6f MHz, %.3f MS/s, path %s, gain %.1f dB, LPF %.3f MHz\n",
        static_cast<unsigned>(cfg_.channel),
        cfg_.frequency / 1e6,
        cfg_.sampleRate / 1e6,
        paths[pathIndex_].c_str(),
        gainDb,
        cfg_.lpf / 1e6);

    OpStatus st;
    try
    {
        st = dev_->Configure(sc, 0);
    } catch (const std::exception& e)
    {
        std::fprintf(stderr, "ERROR: Configure failed: %s\n", e.what());
        return false;
    }
    if (st != OpStatus::Success)
    {
        std::fprintf(stderr, "ERROR: Configure failed: %s\n", lime::GetLastErrorMessageCString());
        return false;
    }

    // Read back
    uint32_t rfRate = 0;
    const double hostRate = dev_->GetSampleRate(0, TRXDir::Tx, cfg_.channel, &rfRate);
    const double lo = dev_->GetFrequency(0, TRXDir::Tx, cfg_.channel);
    double gainRb = 0.0;
    const bool gainOk = dev_->GetGain(0, TRXDir::Tx, cfg_.channel, eGainTypes::GENERIC, gainRb) == OpStatus::Success;
    const uint8_t ant = dev_->GetAntenna(0, TRXDir::Tx, cfg_.channel);
    const double lpf = dev_->GetLowPassFilter(0, TRXDir::Tx, cfg_.channel);

    std::printf("Actual: sample rate %.6f MS/s (RF %.3f MS/s), LO %.6f MHz, gain ", hostRate / 1e6, rfRate / 1e6, lo / 1e6);
    if (gainOk)
        std::printf("%.1f dB", gainRb);
    else
        std::printf("n/a");
    std::printf(", path %s", ant < paths.size() ? paths[ant].c_str() : "?");
    // GetLowPassFilter() returns a cache that Configure() does not update
    // (0 = unknown); the library logs the value it set.
    if (lpf > 0.0)
        std::printf(", LPF %.3f MHz", lpf / 1e6);
    std::printf("\n");
    return true;
}

bool LimeTx::startStream()
{
    lime::StreamConfig sc;
    sc.channels[TRXDir::Tx] = { cfg_.channel };
    sc.format = lime::DataFormat::I12;
    sc.linkFormat = lime::DataFormat::I12;
    sc.hintSampleRate = cfg_.sampleRate;

    stream_ = dev_->StreamCreate(sc, 0);
    if (!stream_)
    {
        std::fprintf(stderr, "ERROR: StreamCreate failed: %s\n", lime::GetLastErrorMessageCString());
        return false;
    }
    if (stream_->Start() != OpStatus::Success)
    {
        std::fprintf(stderr, "ERROR: Stream start failed: %s\n", lime::GetLastErrorMessageCString());
        stream_.reset();
        return false;
    }
    streaming_ = true;
    txTimestamp_ = 0;
    return true;
}

uint32_t LimeTx::transmit(const int16_t* iq, uint32_t n)
{
    const lime::complex12_t* bufs[1] = { reinterpret_cast<const lime::complex12_t*>(iq) };
#if LIMEGPSNG_TX_API_TRANSMIT
    lime::StreamTxMeta meta{};
    meta.hasTimestamp = false;
    meta.flags = 0;
    const uint32_t sent = stream_->Transmit(bufs, n, &meta);
#else
    // v25.1.0 StreamTx dereferences meta when a partial packet is pending,
    // so always pass one, with a contiguous timestamp.
    lime::StreamMeta meta{};
    meta.timestamp = txTimestamp_;
    meta.waitForTimestamp = false;
    meta.flushPartialPacket = false;
    const uint32_t sent = stream_->StreamTx(bufs, n, &meta);
#endif
    txTimestamp_ += sent;
    return sent;
}

bool LimeTx::streamStatus(lime::StreamStats& tx)
{
    if (!stream_)
        return false;
    stream_->StreamStatus(nullptr, &tx);
    return true;
}

void LimeTx::close()
{
    if (stream_)
    {
        if (streaming_)
            stream_->Stop();
        streaming_ = false;
        stream_.reset();
    }
    if (dev_)
    {
        dev_->EnableChannel(0, TRXDir::Tx, cfg_.channel, false);
        lime::DeviceRegistry::freeDevice(dev_);
        dev_ = nullptr;
    }
}
