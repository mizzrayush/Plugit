#pragma once
#include <functional>
#include <string>
#include <string_view>

namespace plugit::editor {

struct UpdateCheckConfig {
    bool optInEnabled = false;       // Strictly OFF by default (7.141)
    std::string feedUrl;             // Empty by default — zero background requests
    std::string currentVersion{"1.0.0"};
};

struct UpdateCheckResult {
    bool attempted = false;
    bool networkError = false;
    bool updateAvailable = false;
    std::string latestVersion;
    std::string releaseUrl;
    std::string releaseNotes;
    std::string message;
};

/**
 * @brief Opt-in manual update checker (Phase 7.141).
 *
 * Guarantees:
 * - Off by default, empty URL by default, zero automatic startup/timer polling.
 * - Zero telemetry parameters appended to requests.
 * - Opens release URLs only over https:// (plus localhost/127.0.0.1 for local tests).
 */
class UpdateChecker final {
public:
    using FetchFn = std::function<bool(const std::string& url, std::string& responseBody, std::string& errOut)>;
    using LaunchUrlFn = std::function<bool(const std::string& url)>;

    UpdateChecker() = default;
    explicit UpdateChecker(FetchFn fetchFn, LaunchUrlFn launchFn = nullptr);

    [[nodiscard]] UpdateCheckResult checkManually(const UpdateCheckConfig& cfg) const;
    [[nodiscard]] bool openReleasePage(const std::string& url) const;

    [[nodiscard]] static int compareSemVer(std::string_view a, std::string_view b) noexcept;
    [[nodiscard]] static bool isSafeFeedUrl(std::string_view url) noexcept;
    [[nodiscard]] static bool isSafeReleaseUrl(std::string_view url) noexcept;

private:
    FetchFn fetchFn_;
    LaunchUrlFn launchFn_;
};

} // namespace plugit::editor
