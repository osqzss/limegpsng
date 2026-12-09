// Command line options of limegpsng (the generator options are also usable
// by generator-only tools, see OptionSet).

#ifndef LIMEGPSNG_OPTIONS_HPP
#define LIMEGPSNG_OPTIONS_HPP

#include "LimeTx.hpp"
#include "gpssim_io.h"

struct Options {
    gpssim_opt_t gen; // generator options
    LimeTxConfig tx; // device options (not used with OptionSet::GeneratorOnly)
    bool verbose = false;
    bool list = false;
};

enum class OptionSet { Full, GeneratorOnly };

// Parse argv. Returns -1 to continue, otherwise the exit code
// (0 after --help). Generator defaults are the uhdgps defaults.
int parseOptions(int argc, char** argv, Options& o, OptionSet set);

void printUsage(const char* prog, OptionSet set);

#endif
