#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace plugit::runtime {

class PlugitAudioProcessor;

// Opt-in commercial licensing & trial overlay mounted in PlugitPerformEditor
// ONLY when RuntimeConfig::licensingUi.enabled is true (strictly OFF by default, ADR-013).
class LicenseOverlayComponent : public juce::Component {
public:
    using HttpPostFn = std::function<bool(const std::string& httpsUrl,
                                          const std::string& jsonBody,
                                          std::string& responseBodyOut,
                                          std::string& errOut)>;

    explicit LicenseOverlayComponent(PlugitAudioProcessor& processor);
    ~LicenseOverlayComponent() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void refreshState();
    [[nodiscard]] bool isAuthorized() const noexcept { return authorized_; }
    [[nodiscard]] bool isTrialActive() const noexcept { return trialActive_; }
    [[nodiscard]] int trialDaysRemaining() const noexcept { return trialDaysRemaining_; }
    [[nodiscard]] juce::String badgeText() const;
    [[nodiscard]] juce::String statusText() const { return statusLabel_.getText(); }

    // Generic HTTPS JSON activation / deactivation & local trial hooks
    bool attemptActivate(const juce::String& serialKey, const juce::String& email);
    void attemptActivateAsync(const juce::String& serialKey, const juce::String& email);
    bool deactivateLicense();
    void deactivateLicenseAsync();
    [[nodiscard]] bool isNetworkRequestBusy() const noexcept { return networkBusy_; }
    bool continueTrial();
    bool importKeyFile(const std::filesystem::path& filePath);
    [[nodiscard]] bool canOpenPurchaseUrl() const noexcept;
    void setStateFilePathOverrideForTests(std::filesystem::path p);
    void setHttpPostFnForTests(HttpPostFn fn) { httpPostOverride_ = std::move(fn); }

    std::function<void()> onDismiss;
    std::function<void()> onStateChanged;

private:
    [[nodiscard]] std::filesystem::path stateFilePath() const;
    bool postLicensingJson(const std::string& url,
                           const std::string& jsonBody,
                           std::string& responseOut,
                           std::string& errOut) const;
    void setNetworkBusy(bool busy);
    void applyActivationJsonResult(const juce::String& trimmedKey,
                                   const juce::String& email,
                                   bool postOk,
                                   const std::string& respBody,
                                   const std::string& err);
    void finishDeactivationUi();
    void loadLocalState();
    void saveLocalState() const;

    PlugitAudioProcessor& processor_;
    std::filesystem::path statePathOverride_;
    HttpPostFn httpPostOverride_;
    bool networkBusy_ = false;
    std::shared_ptr<std::atomic<bool>> cancelFlag_ = std::make_shared<std::atomic<bool>>(false);
    bool authorized_ = false;
    bool trialActive_ = false;
    int trialDaysRemaining_ = 0;
    int64_t trialStartEpochSec_ = 0;
    juce::String storedEmail_;
    juce::String storedKeyRaw_;
    juce::String storedKeyMasked_;

    juce::Label titleLabel_;
    juce::Label subtitleLabel_;
    juce::TextEditor emailEditor_;
    juce::TextEditor serialEditor_;
    juce::TextButton activateBtn_{"Activate"};
    juce::TextButton deactivateBtn_{"Deactivate License"};
    juce::TextButton importKeyBtn_{"Import Key File..."};
    juce::TextButton trialBtn_{"Continue Trial"};
    juce::TextButton purchaseBtn_{"Purchase License"};
    juce::TextButton closeBtn_{"Close"};
    juce::Label statusLabel_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LicenseOverlayComponent)
};

} // namespace plugit::runtime
