#pragma once
#include <cstdint>

/**
 * @file PlugitLicensingHooks.h
 * @brief Optional maker-owned licensing extension point (Phase 7.143, ADR-013).
 *
 * Plugit itself ships NO DRM, serial-key validation, trial clock, or activation
 * network calls. In default builds (`PLUGIT_CUSTOM_LICENSING=0`), every hook
 * compiles away to inline no-ops emitting zero licensing symbols.
 *
 * Makers who build plugins with `-DPLUGIT_CUSTOM_LICENSING=1` can supply strong
 * C-linkage definitions of `plugit_license_on_load`, `plugit_license_on_periodic_check`,
 * and `plugit_license_on_state_query` in one linked `.cpp` file to override the
 * built-in weak defaults below.
 */

namespace plugit::runtime::licensing {

struct LicenseContext {
    const char* pluginName = "";
    const char* companyName = "";
    const char* bundleId = "";
    const char* version = "";
};

struct LicenseState {
    bool authorized = true;
    int32_t statusCode = 0;
    int32_t trialDaysRemaining = 0;
    const char* statusMessage = "";
};

} // namespace plugit::runtime::licensing

#if defined(PLUGIT_CUSTOM_LICENSING) && PLUGIT_CUSTOM_LICENSING

extern "C" {
int plugit_license_on_load(const plugit::runtime::licensing::LicenseContext* ctx,
                           plugit::runtime::licensing::LicenseState* stateOut) noexcept;
int plugit_license_on_periodic_check(const plugit::runtime::licensing::LicenseContext* ctx,
                                     plugit::runtime::licensing::LicenseState* stateOut) noexcept;
int plugit_license_on_state_query(const plugit::runtime::licensing::LicenseContext* ctx,
                                  plugit::runtime::licensing::LicenseState* stateOut) noexcept;
int plugit_license_on_activate(const plugit::runtime::licensing::LicenseContext* ctx,
                               const char* key,
                               const char* email,
                               plugit::runtime::licensing::LicenseState* stateOut) noexcept;

#ifndef PLUGIT_LICENSING_OMIT_WEAK_DEFAULTS
inline int plugit_license_default_on_load(const plugit::runtime::licensing::LicenseContext*,
                                          plugit::runtime::licensing::LicenseState* stateOut) noexcept
{
    if (stateOut) *stateOut = {true, 0};
    return 1;
}
inline int plugit_license_default_on_periodic_check(const plugit::runtime::licensing::LicenseContext*,
                                                    plugit::runtime::licensing::LicenseState* stateOut) noexcept
{
    if (stateOut) *stateOut = {true, 0};
    return 1;
}
inline int plugit_license_default_on_state_query(const plugit::runtime::licensing::LicenseContext*,
                                                 plugit::runtime::licensing::LicenseState* stateOut) noexcept
{
    if (stateOut) *stateOut = {true, 0};
    return 1;
}
inline int plugit_license_default_on_activate(const plugit::runtime::licensing::LicenseContext*,
                                              const char*,
                                              const char*,
                                              plugit::runtime::licensing::LicenseState* stateOut) noexcept
{
    if (stateOut) *stateOut = {true, 0, 0, "Activated"};
    return 1;
}
#if defined(_MSC_VER)
#if defined(_M_X64) || defined(_M_ARM64)
#pragma comment(linker, "/alternatename:plugit_license_on_load=plugit_license_default_on_load")
#pragma comment(linker, "/alternatename:plugit_license_on_periodic_check=plugit_license_default_on_periodic_check")
#pragma comment(linker, "/alternatename:plugit_license_on_state_query=plugit_license_default_on_state_query")
#pragma comment(linker, "/alternatename:plugit_license_on_activate=plugit_license_default_on_activate")
#else
#pragma comment(linker, "/alternatename:_plugit_license_on_load=_plugit_license_default_on_load")
#pragma comment(linker, "/alternatename:_plugit_license_on_periodic_check=_plugit_license_default_on_periodic_check")
#pragma comment(linker, "/alternatename:_plugit_license_on_state_query=_plugit_license_default_on_state_query")
#pragma comment(linker, "/alternatename:_plugit_license_on_activate=_plugit_license_default_on_activate")
#endif
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((weak)) int plugit_license_on_load(
    const plugit::runtime::licensing::LicenseContext*,
    plugit::runtime::licensing::LicenseState* stateOut) noexcept
{
    if (stateOut) *stateOut = {true, 0};
    return 1;
}
__attribute__((weak)) int plugit_license_on_periodic_check(
    const plugit::runtime::licensing::LicenseContext*,
    plugit::runtime::licensing::LicenseState* stateOut) noexcept
{
    if (stateOut) *stateOut = {true, 0};
    return 1;
}
__attribute__((weak)) int plugit_license_on_state_query(
    const plugit::runtime::licensing::LicenseContext*,
    plugit::runtime::licensing::LicenseState* stateOut) noexcept
{
    if (stateOut) *stateOut = {true, 0};
    return 1;
}
__attribute__((weak)) int plugit_license_on_activate(
    const plugit::runtime::licensing::LicenseContext*,
    const char*,
    const char*,
    plugit::runtime::licensing::LicenseState* stateOut) noexcept
{
    if (stateOut) *stateOut = {true, 0, 0, "Activated"};
    return 1;
}
#endif
#endif // PLUGIT_LICENSING_OMIT_WEAK_DEFAULTS
}

namespace plugit::runtime::licensing {

inline bool invokeOnLoad(const LicenseContext& ctx, LicenseState& stateOut) noexcept
{
    return plugit_license_on_load(&ctx, &stateOut) != 0;
}

inline bool invokeOnPeriodicCheck(const LicenseContext& ctx, LicenseState& stateOut) noexcept
{
    return plugit_license_on_periodic_check(&ctx, &stateOut) != 0;
}

inline bool invokeOnStateQuery(const LicenseContext& ctx, LicenseState& stateOut) noexcept
{
    return plugit_license_on_state_query(&ctx, &stateOut) != 0;
}

inline bool invokeOnActivate(const LicenseContext& ctx, const char* key, const char* email, LicenseState& stateOut) noexcept
{
    return plugit_license_on_activate(&ctx, key, email, &stateOut) != 0;
}

} // namespace plugit::runtime::licensing

#else // Default build: ZERO licensing symbols compiled

namespace plugit::runtime::licensing {

inline constexpr bool invokeOnLoad(const LicenseContext&, LicenseState& stateOut) noexcept
{
    stateOut = {true, 0};
    return true;
}

inline constexpr bool invokeOnPeriodicCheck(const LicenseContext&, LicenseState& stateOut) noexcept
{
    stateOut = {true, 0};
    return true;
}

inline constexpr bool invokeOnStateQuery(const LicenseContext&, LicenseState& stateOut) noexcept
{
    stateOut = {true, 0, 0, ""};
    return true;
}

inline constexpr bool invokeOnActivate(const LicenseContext&, const char*, const char*, LicenseState& stateOut) noexcept
{
    stateOut = {true, 0, 0, ""};
    return true;
}

} // namespace plugit::runtime::licensing

#endif
