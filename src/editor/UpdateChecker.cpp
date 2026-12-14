#include "plugit/editor/UpdateChecker.h"
#include <juce_core/juce_core.h>
#include <nlohmann/json.hpp>
#include <array>
#include <cctype>
#include <cstdlib>

namespace plugit::editor {
namespace {

bool defaultHttpGet(const std::string& url, std::string& responseBody, std::string& errOut)
{
    const juce::URL u{juce::String(url)};
    auto options = juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress)
                       .withConnectionTimeoutMs(4000)
                       .withNumRedirectsToFollow(3);
    std::unique_ptr<juce::InputStream> stream(u.createInputStream(options));
    if (!stream) {
        errOut = "Could not connect to update feed.";
        return false;
    }
    constexpr int64_t kMaxResponseBytes = 256 * 1024;
    juce::MemoryBlock block;
    stream->readIntoMemoryBlock(block, kMaxResponseBytes);
    responseBody.assign(static_cast<const char*>(block.getData()), block.getSize());
    if (responseBody.empty()) {
        errOut = "Update feed returned an empty response.";
        return false;
    }
    return true;
}

bool defaultLaunchBrowser(const std::string& url)
{
    return juce::URL(juce::String(url)).launchInDefaultBrowser();
}

std::array<int, 3> parseSemVerParts(std::string_view v) noexcept
{
    std::array<int, 3> out{0, 0, 0};
    if (!v.empty() && (v.front() == 'v' || v.front() == 'V'))
        v.remove_prefix(1);
    size_t pos = 0;
    for (size_t idx = 0; idx < 3 && pos < v.size(); ++idx) {
        int val = 0;
        bool anyDigit = false;
        while (pos < v.size() && std::isdigit(static_cast<unsigned char>(v[pos]))) {
            anyDigit = true;
            val = val * 10 + (v[pos] - '0');
            ++pos;
        }
        if (!anyDigit)
            break;
        out[idx] = val;
        if (pos < v.size() && v[pos] == '.')
            ++pos;
        else
            break;
    }
    return out;
}

bool startsWithNoCase(std::string_view s, std::string_view prefix) noexcept
{
    if (s.size() < prefix.size())
        return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(prefix[i])))
            return false;
    }
    return true;
}

} // namespace

UpdateChecker::UpdateChecker(FetchFn fetchFn, LaunchUrlFn launchFn)
    : fetchFn_(std::move(fetchFn))
    , launchFn_(std::move(launchFn))
{
}

int UpdateChecker::compareSemVer(std::string_view a, std::string_view b) noexcept
{
    const auto pa = parseSemVerParts(a);
    const auto pb = parseSemVerParts(b);
    for (size_t i = 0; i < 3; ++i) {
        if (pa[i] < pb[i]) return -1;
        if (pa[i] > pb[i]) return 1;
    }
    return 0;
}

bool UpdateChecker::isSafeFeedUrl(std::string_view url) noexcept
{
    if (startsWithNoCase(url, "https://"))
        return url.size() > 8;
    if (startsWithNoCase(url, "http://127.0.0.1") || startsWithNoCase(url, "http://localhost"))
        return true;
    return false;
}

bool UpdateChecker::isSafeReleaseUrl(std::string_view url) noexcept
{
    return startsWithNoCase(url, "https://") && url.size() > 8;
}

UpdateCheckResult UpdateChecker::checkManually(const UpdateCheckConfig& cfg) const
{
    UpdateCheckResult res;
    if (!cfg.optInEnabled) {
        res.message = "Update check is disabled (opt-in off).";
        return res;
    }
    if (cfg.feedUrl.empty()) {
        res.message = "No update feed URL configured.";
        return res;
    }
    if (!isSafeFeedUrl(cfg.feedUrl)) {
        res.networkError = true;
        res.message = "Rejected insecure update feed URL (HTTPS required).";
        return res;
    }

    res.attempted = true;
    std::string body, err;
    const auto& fetcher = fetchFn_ ? fetchFn_ : FetchFn(defaultHttpGet);
    if (!fetcher(cfg.feedUrl, body, err)) {
        res.networkError = true;
        res.message = err.empty() ? "Update check failed." : err;
        return res;
    }

    try {
        const auto j = nlohmann::json::parse(body);
        if (!j.is_object() || !j.contains("version") || !j["version"].is_string()) {
            res.networkError = true;
            res.message = "Malformed update feed JSON (missing version).";
            return res;
        }
        res.latestVersion = j.value("version", "");
        res.releaseUrl = j.value("releaseUrl", "");
        res.releaseNotes = j.value("notes", "");
        if (res.latestVersion.empty()) {
            res.networkError = true;
            res.message = "Empty version field in update feed.";
            return res;
        }
        if (compareSemVer(cfg.currentVersion, res.latestVersion) < 0) {
            res.updateAvailable = true;
            res.message = "Update available: " + res.latestVersion + " (current: " + cfg.currentVersion + ").";
        } else {
            res.updateAvailable = false;
            res.message = "You are up to date (" + cfg.currentVersion + ").";
        }
    } catch (const std::exception& ex) {
        res.networkError = true;
        res.message = std::string("Malformed update feed JSON: ") + ex.what();
    }
    return res;
}

bool UpdateChecker::openReleasePage(const std::string& url) const
{
    if (!isSafeReleaseUrl(url))
        return false;
    const auto& launcher = launchFn_ ? launchFn_ : LaunchUrlFn(defaultLaunchBrowser);
    return launcher(url);
}

} // namespace plugit::editor
