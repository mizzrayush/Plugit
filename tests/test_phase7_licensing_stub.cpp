// Compiled with PLUGIT_CUSTOM_LICENSING=1 in tests/CMakeLists.txt to prove
// that a maker-supplied custom licensing module compiles and links cleanly (7.143/7.144).
#include "plugit/runtime/PlugitLicensingHooks.h"

namespace {
int g_lastCode = 0;
}

extern "C" {

int plugit_license_on_load(const plugit::runtime::licensing::LicenseContext* ctx,
                           plugit::runtime::licensing::LicenseState* stateOut) noexcept
{
    g_lastCode = (ctx && ctx->pluginName && ctx->pluginName[0] != '\0') ? 701 : 700;
    if (stateOut) *stateOut = {true, g_lastCode};
    return 1;
}

int plugit_license_on_periodic_check(const plugit::runtime::licensing::LicenseContext*,
                                     plugit::runtime::licensing::LicenseState* stateOut) noexcept
{
    if (stateOut) *stateOut = {true, g_lastCode + 1};
    return 1;
}

int plugit_license_on_state_query(const plugit::runtime::licensing::LicenseContext*,
                                  plugit::runtime::licensing::LicenseState* stateOut) noexcept
{
    if (stateOut) *stateOut = {true, g_lastCode + 2};
    return 1;
}

} // extern "C"

int plugitCustomLicensingStubSampleRun(int* outLoadCode, int* outPeriodicCode, int* outQueryCode) noexcept
{
    using namespace plugit::runtime::licensing;
    const LicenseContext ctx{"CustomSynth", "MakerAudio", "com.maker.synth", "1.0.0"};
    LicenseState s1{}, s2{}, s3{};
    const bool ok1 = invokeOnLoad(ctx, s1);
    const bool ok2 = invokeOnPeriodicCheck(ctx, s2);
    const bool ok3 = invokeOnStateQuery(ctx, s3);
    if (outLoadCode) *outLoadCode = s1.statusCode;
    if (outPeriodicCode) *outPeriodicCode = s2.statusCode;
    if (outQueryCode) *outQueryCode = s3.statusCode;
    return (ok1 && ok2 && ok3 && s1.authorized && s2.authorized && s3.authorized) ? 1 : 0;
}
