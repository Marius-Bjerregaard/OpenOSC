#pragma once
// This fork's build identity, beside upstream's version. The fork's CI numbers its builds
// (OPENOSC_FORK_BUILD in the environment, scripts/build.py): "m12"; a local build is "dev".
// *IDN? keeps upstream's version text, which clients parse; SYSTem:FORK? and the About page show this.
#ifndef OPENOSC_VERSION
#define OPENOSC_VERSION "development"
#endif
#ifndef OPENOSC_FORK
#define OPENOSC_FORK "dev"
#endif
namespace openosc {
struct ForkBuild {
    static constexpr const char *Name = "marius";
    static constexpr const char *Build = OPENOSC_FORK;
    static constexpr const char *Version = OPENOSC_VERSION " " OPENOSC_FORK; // "0.23.11 m12"
};
} // namespace openosc
