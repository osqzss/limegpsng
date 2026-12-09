#include "Options.hpp"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <getopt.h>

namespace {

enum LongOpt {
    OPT_DEVICE = 256,
    OPT_CHANNEL,
    OPT_PATH,
    OPT_GAIN_DB,
    OPT_LIST,
};

bool parseDouble(const char* s, double& out)
{
    char* end = nullptr;
    errno = 0;
    out = std::strtod(s, &end);
    return errno == 0 && end != s && *end == '\0';
}

bool parseLong(const char* s, long& out)
{
    char* end = nullptr;
    errno = 0;
    out = std::strtol(s, &end, 10);
    return errno == 0 && end != s && *end == '\0';
}

bool copyPath(char* dst, const char* src, const char* what)
{
    if (std::strlen(src) >= MAX_CHAR)
    {
        std::fprintf(stderr, "ERROR: %s name too long (max %d characters).\n", what, MAX_CHAR - 1);
        return false;
    }
    std::strcpy(dst, src);
    return true;
}

// -t / -T date parsing, same rules as uhdgps.
bool parseDateTime(const char* s, gpstime_t& g)
{
    datetime_t t0;
    if (std::strncmp(s, "now", 3) == 0)
    {
        std::time_t timer = std::time(nullptr);
        std::tm gmt;
        gmtime_r(&timer, &gmt);
        t0.y = gmt.tm_year + 1900;
        t0.m = gmt.tm_mon + 1;
        t0.d = gmt.tm_mday;
        t0.hh = gmt.tm_hour;
        t0.mm = gmt.tm_min;
        t0.sec = static_cast<double>(gmt.tm_sec);
        date2gps(&t0, &g);
        return true;
    }

    if (std::sscanf(s, "%d/%d/%d,%d:%d:%lf", &t0.y, &t0.m, &t0.d, &t0.hh, &t0.mm, &t0.sec) != 6 || t0.y <= 1980 ||
        t0.m < 1 || t0.m > 12 || t0.d < 1 || t0.d > 31 || t0.hh < 0 || t0.hh > 23 || t0.mm < 0 || t0.mm > 59 ||
        t0.sec < 0.0 || t0.sec >= 60.0)
        return false;
    t0.sec = std::floor(t0.sec);
    date2gps(&t0, &g);
    return true;
}

} // namespace

void printUsage(const char* prog, OptionSet set)
{
    if (set == OptionSet::GeneratorOnly)
        std::printf("Usage: %s <output.iq> [options]\n"
                    "Writes the generator output (interleaved int16 I/Q, 2.5 MS/s) to a file.\n",
            prog);
    else
        std::printf("Usage: %s [options]\n", prog);

    std::printf("Options:\n"
                "  -e <gps_nav>      RINEX navigation file for GPS ephemerides (required)\n"
                "  -y <yuma_alm>     YUMA almanac file for GPS almanacs\n"
                "  -u <user_motion>  User motion file (dynamic mode)\n"
                "  -g <nmea_gga>     NMEA GGA stream (dynamic mode)\n"
                "  -l <location>     Lat,Lon,Hgt (static mode) e.g. 35.274,137.014,100\n"
                "  -t <date,time>    Scenario start time YYYY/MM/DD,hh:mm:ss\n"
                "  -T <date,time>    Overwrite TOC and TOE to scenario start time ('now' allowed)\n"
                "  -d <duration>     Duration [sec] (max: %.0f)\n",
        static_cast<double>(USER_MOTION_SIZE) / 10.0);
    if (set == OptionSet::Full)
        std::printf("  -a <rf_gain>      Normalized TX gain [0.0 ... 1.0] (default: 0.1)\n");
    std::printf("  -m <elv_mask>     Elevation mask [deg] (default: 0)\n"
                "  -I                Disable ionospheric delay for spacecraft scenario\n"
                "  -N                Disable tropospheric delay\n"
                "  -p                Disable path loss and hold power level constant\n");
    if (set == OptionSet::Full)
        std::printf("  -v                Verbose output (device and stream status)\n"
                    "  --device <str>    Device filter (name, serial or handle string)\n"
                    "  --channel <n>     TX channel (default: 0)\n"
                    "  --path <name>     TX path name (default: measured board default, see --list)\n"
                    "  --gain-db <dB>    TX gain in dB (overrides -a)\n"
                    "  --list            List devices, TX paths and gain ranges, then exit\n");
    std::printf("  -h, --help        Show this help\n");
}

int parseOptions(int argc, char** argv, Options& o, OptionSet set)
{
    // Generator defaults: same as uhdgps
    std::memset(&o.gen, 0, sizeof(o.gen));
    o.gen.g0.week = -1;
    o.gen.g0.sec = 0.0;
    o.gen.iduration = USER_MOTION_SIZE;
    o.gen.verb = TRUE;
    o.gen.nmeaGGA = FALSE;
    o.gen.staticLocationMode = TRUE;
    o.gen.llh[0] = 40.7850916 / R2D;
    o.gen.llh[1] = -73.968285 / R2D;
    o.gen.llh[2] = 100.0;
    o.gen.timeoverwrite = FALSE;
    o.gen.iono_enable = TRUE;
    o.gen.tropo_enable = TRUE;
    o.gen.elvmask = 0.0;
    o.gen.path_loss_enable = TRUE;

    static const struct option longFull[] = {
        { "device", required_argument, nullptr, OPT_DEVICE },
        { "channel", required_argument, nullptr, OPT_CHANNEL },
        { "path", required_argument, nullptr, OPT_PATH },
        { "gain-db", required_argument, nullptr, OPT_GAIN_DB },
        { "list", no_argument, nullptr, OPT_LIST },
        { "help", no_argument, nullptr, 'h' },
        { nullptr, 0, nullptr, 0 },
    };
    static const struct option longGen[] = {
        { "help", no_argument, nullptr, 'h' },
        { nullptr, 0, nullptr, 0 },
    };
    const bool full = set == OptionSet::Full;
    const char* shortOpts = full ? "e:y:u:g:l:T:t:d:a:m:INpvh" : "e:y:u:g:l:T:t:d:m:INph";

    int c;
    double d;
    long l;
    while ((c = getopt_long(argc, argv, shortOpts, full ? longFull : longGen, nullptr)) != -1)
    {
        switch (c)
        {
        case 'e':
            if (!copyPath(o.gen.navfile, optarg, "Navigation file"))
                return 1;
            break;
        case 'y':
            if (!copyPath(o.gen.almfile, optarg, "Almanac file"))
                return 1;
            break;
        case 'u':
            if (!copyPath(o.gen.umfile, optarg, "User motion file"))
                return 1;
            o.gen.nmeaGGA = FALSE;
            o.gen.staticLocationMode = FALSE;
            break;
        case 'g':
            if (!copyPath(o.gen.umfile, optarg, "NMEA GGA file"))
                return 1;
            o.gen.nmeaGGA = TRUE;
            o.gen.staticLocationMode = FALSE;
            break;
        case 'l':
            if (std::sscanf(optarg, "%lf,%lf,%lf", &o.gen.llh[0], &o.gen.llh[1], &o.gen.llh[2]) != 3)
            {
                std::fprintf(stderr, "ERROR: Invalid location: %s\n", optarg);
                return 1;
            }
            if (std::fabs(o.gen.llh[0]) > 90.0 || std::fabs(o.gen.llh[1]) > 180.0)
            {
                std::fprintf(stderr, "ERROR: Location out of range (latitude -90 ... 90, longitude -180 ... 180): %s\n", optarg);
                return 1;
            }
            o.gen.llh[0] /= R2D;
            o.gen.llh[1] /= R2D;
            o.gen.nmeaGGA = FALSE;
            o.gen.staticLocationMode = TRUE;
            break;
        case 'T':
            o.gen.timeoverwrite = TRUE;
            /* fall through */
        case 't':
            if (!parseDateTime(optarg, o.gen.g0))
            {
                std::fprintf(stderr, "ERROR: Invalid date and time: %s\n", optarg);
                return 1;
            }
            break;
        case 'd':
            if (!parseDouble(optarg, d) || d <= 0.0 || d > static_cast<double>(USER_MOTION_SIZE) / 10.0)
            {
                std::fprintf(stderr, "ERROR: Invalid duration: %s\n", optarg);
                return 1;
            }
            o.gen.iduration = static_cast<int>(d * 10.0 + 0.5);
            break;
        case 'a':
            if (!parseDouble(optarg, d) || d < 0.0 || d > 1.0)
            {
                std::fprintf(stderr, "ERROR: Invalid gain (0.0 ... 1.0): %s\n", optarg);
                return 1;
            }
            o.tx.gainNorm = d;
            break;
        case 'm':
            if (!parseDouble(optarg, d) || d < 0.0 || d > 90.0)
            {
                std::fprintf(stderr, "ERROR: Invalid elevation mask: %s\n", optarg);
                return 1;
            }
            o.gen.elvmask = d;
            break;
        case 'I':
            o.gen.iono_enable = FALSE;
            break;
        case 'N':
            o.gen.tropo_enable = FALSE;
            break;
        case 'p':
            o.gen.path_loss_enable = FALSE;
            break;
        case 'v':
            o.verbose = true;
            break;
        case OPT_DEVICE:
            o.tx.deviceFilter = optarg;
            break;
        case OPT_CHANNEL:
            if (!parseLong(optarg, l) || l < 0 || l > 255)
            {
                std::fprintf(stderr, "ERROR: Invalid channel: %s\n", optarg);
                return 1;
            }
            o.tx.channel = static_cast<uint8_t>(l);
            break;
        case OPT_PATH:
            o.tx.txPath = optarg;
            break;
        case OPT_GAIN_DB:
            if (!parseDouble(optarg, d))
            {
                std::fprintf(stderr, "ERROR: Invalid gain: %s\n", optarg);
                return 1;
            }
            o.tx.gainDb = d;
            break;
        case OPT_LIST:
            o.list = true;
            break;
        case 'h':
            printUsage(argv[0], set);
            return 0;
        default:
            printUsage(argv[0], set);
            return 1;
        }
    }

    if (optind < argc)
    {
        std::fprintf(stderr, "ERROR: Unexpected argument: %s\n", argv[optind]);
        return 1;
    }

    o.tx.verbose = o.verbose;

    if (o.list)
        return -1;

    if (o.gen.navfile[0] == 0)
    {
        std::fprintf(stderr, "ERROR: GPS ephemeris file is not specified.\n");
        return 1;
    }
    if (o.gen.umfile[0] == 0 && !o.gen.staticLocationMode)
    {
        std::fprintf(stderr, "ERROR: User motion file / NMEA GGA stream is not specified.\n");
        std::fprintf(stderr, "You may use -l to specify the static location directly.\n");
        return 1;
    }
    return -1;
}
