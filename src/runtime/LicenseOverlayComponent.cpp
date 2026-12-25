#include "plugit/runtime/LicenseOverlayComponent.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/PlugitLicensingHooks.h"
#include "plugit/runtime/UserPresetStore.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <sstream>
#include <thread>

namespace plugit::runtime {

namespace {

int64_t nowEpochSeconds() noexcept
{
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

juce::String maskKey(const juce::String& key)
{
    if (key.length() <= 6)
        return "******";
    return key.substring(0, 3) + "..." + key.substring(key.length() - 3);
}

bool isHttpsUrl(const std::string& url) noexcept
{
    return url.size() > 8 && (url.rfind("https://", 0) == 0 || url.rfind("HTTPS://", 0) == 0);
}

bool defaultHttpsPostJson(const std::string& url,
                          const std::string& jsonBody,
                          std::string& responseOut,
                          std::string& errOut)
{
    if (!isHttpsUrl(url)) {
        errOut = "Activation endpoint must use https://";
        return false;
    }
    juce::URL req{juce::String(url)};
    req = req.withPOSTData(juce::String(jsonBody));
    int statusCode = 0;
    const auto opts = juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inPostData)
                          .withExtraHeaders("Content-Type: application/json\r\nAccept: application/json\r\n")
                          .withConnectionTimeoutMs(8000)
                          .withStatusCode(&statusCode);
    std::unique_ptr<juce::InputStream> stream(req.createInputStream(opts));
    if (!stream) {
        errOut = "Could not reach activation server (check internet or JUCE_USE_CURL=1).";
        return false;
    }
    responseOut = stream->readEntireStreamAsString().toStdString();
    if (statusCode >= 400) {
        errOut = "Server returned HTTP " + std::to_string(statusCode) + ".";
        return false;
    }
    errOut.clear();
    return true;
}

} // namespace

LicenseOverlayComponent::LicenseOverlayComponent(PlugitAudioProcessor& processor)
    : processor_(processor)
{
    const auto& cfg = processor_.runtimeConfig();
    const auto& lic = cfg.licensingUi;

    titleLabel_.setText(cfg.pluginName + " Licensing", juce::dontSendNotification);
    titleLabel_.setFont(juce::Font(juce::FontOptions(20.0f).withStyle("Bold")));
    titleLabel_.setColour(juce::Label::textColourId, juce::Colour(0xfff1f5f9u));
    addAndMakeVisible(titleLabel_);

    const juce::String vendor = lic.vendorName.empty() ? cfg.companyName : juce::String(lic.vendorName);
    subtitleLabel_.setText("Issued by " + vendor + " — enter your license key or start a local trial.",
                           juce::dontSendNotification);
    subtitleLabel_.setFont(juce::Font(juce::FontOptions(12.5f)));
    subtitleLabel_.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8u));
    addAndMakeVisible(subtitleLabel_);

    emailEditor_.setTextToShowWhenEmpty("Email address (optional)", juce::Colour(0xff64748bu));
    serialEditor_.setTextToShowWhenEmpty("License key (e.g. XXXX-XXXX-XXXX-XXXX)", juce::Colour(0xff64748bu));
    for (auto* ed : {&emailEditor_, &serialEditor_}) {
        ed->setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff0f172au));
        ed->setColour(juce::TextEditor::outlineColourId, juce::Colour(0xff334155u));
        ed->setColour(juce::TextEditor::textColourId, juce::Colour(0xffe2e8f0u));
        addAndMakeVisible(*ed);
    }

    auto styleBtn = [this](juce::TextButton& b, uint32_t bg) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(bg));
        b.setColour(juce::TextButton::textColourOffId, juce::Colour(0xfff8fafcu));
        addAndMakeVisible(b);
    };
    styleBtn(activateBtn_, 0xff0284c7u);
    styleBtn(deactivateBtn_, 0xff991b1bu);
    styleBtn(importKeyBtn_, 0xff1e293bu);
    styleBtn(trialBtn_, 0xff0f766eu);
    styleBtn(purchaseBtn_, 0xff334155u);
    styleBtn(closeBtn_, 0xff1e293bu);

    importKeyBtn_.setVisible(lic.allowOfflineKeyFile);
    purchaseBtn_.setVisible(canOpenPurchaseUrl());

    activateBtn_.onClick = [this]() {
        attemptActivateAsync(serialEditor_.getText().trim(), emailEditor_.getText().trim());
    };
    deactivateBtn_.onClick = [this]() {
        deactivateLicenseAsync();
    };
    importKeyBtn_.onClick = [this]() {
        juce::Component::SafePointer<LicenseOverlayComponent> safeThis(this);
        auto chooser = std::make_shared<juce::FileChooser>("Import License Key File", juce::File{}, "*.pluglic;*.json;*.txt");
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                             [safeThis, chooser](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto f = fc.getResult();
            if (f.existsAsFile())
                (void)safeThis->importKeyFile(std::filesystem::path(f.getFullPathName().toWideCharPointer()));
        });
    };
    trialBtn_.onClick = [this]() {
        if (continueTrial() && onDismiss)
            onDismiss();
    };
    purchaseBtn_.onClick = [this]() {
        const juce::String urlStr(processor_.runtimeConfig().licensingUi.purchaseUrl);
        if (urlStr.startsWithIgnoreCase("https://"))
            juce::URL(urlStr).launchInDefaultBrowser();
    };
    closeBtn_.onClick = [this]() {
        if (onDismiss)
            onDismiss();
    };

    statusLabel_.setFont(juce::Font(juce::FontOptions(11.5f)));
    statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xffcbd5e1u));
    addAndMakeVisible(statusLabel_);

    refreshState();
}

LicenseOverlayComponent::~LicenseOverlayComponent()
{
    if (cancelFlag_)
        cancelFlag_->store(true, std::memory_order_release);
}

void LicenseOverlayComponent::setNetworkBusy(bool busy)
{
    networkBusy_ = busy;
    const bool enabled = !busy;
    activateBtn_.setEnabled(enabled);
    deactivateBtn_.setEnabled(enabled);
    importKeyBtn_.setEnabled(enabled);
    serialEditor_.setEnabled(enabled);
    emailEditor_.setEnabled(enabled);
}

void LicenseOverlayComponent::setStateFilePathOverrideForTests(std::filesystem::path p)
{
    statePathOverride_ = std::move(p);
    refreshState();
}

std::filesystem::path LicenseOverlayComponent::stateFilePath() const
{
    if (!statePathOverride_.empty())
        return statePathOverride_;
    const auto& cfg = processor_.runtimeConfig();
    const auto dir = UserPresetStore::defaultPresetDirectory(
        cfg.companyName.isNotEmpty() ? cfg.companyName.toStdString() : std::string("Plugit"),
        cfg.pluginName.isNotEmpty() ? cfg.pluginName.toStdString() : std::string("PlugitPlugin"));
    return dir.parent_path() / "license_state.json";
}

bool LicenseOverlayComponent::postLicensingJson(const std::string& url,
                                                  const std::string& jsonBody,
                                                  std::string& responseOut,
                                                  std::string& errOut) const
{
    if (!isHttpsUrl(url)) {
        errOut = "Activation endpoint must use https://";
        return false;
    }
    if (httpPostOverride_)
        return httpPostOverride_(url, jsonBody, responseOut, errOut);
    return defaultHttpsPostJson(url, jsonBody, responseOut, errOut);
}

bool LicenseOverlayComponent::canOpenPurchaseUrl() const noexcept
{
    return isHttpsUrl(processor_.runtimeConfig().licensingUi.purchaseUrl);
}

void LicenseOverlayComponent::loadLocalState()
{
    authorized_ = false;
    trialStartEpochSec_ = 0;
    storedEmail_.clear();
    storedKeyRaw_.clear();
    storedKeyMasked_.clear();

    const auto p = stateFilePath();
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs)
        return;
    try {
        std::ostringstream ss;
        ss << ifs.rdbuf();
        const auto j = nlohmann::json::parse(ss.str());
        if (!j.is_object())
            return;
        authorized_ = j.value("authorized", false);
        trialStartEpochSec_ = j.value("trialStartEpochSec", int64_t{0});
        storedEmail_ = j.value("email", std::string{});
        storedKeyMasked_ = j.value("keyMasked", std::string{});
    } catch (...) {
    }
}

void LicenseOverlayComponent::saveLocalState() const
{
    const auto p = stateFilePath();
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    if (ec)
        return;
    const nlohmann::json j = {
        {"authorized", authorized_},
        {"trialStartEpochSec", trialStartEpochSec_},
        {"email", storedEmail_.toStdString()},
        {"keyMasked", storedKeyMasked_.toStdString()},
    };
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (ofs)
        ofs << j.dump(2);
}

void LicenseOverlayComponent::refreshState()
{
    loadLocalState();
    const auto& cfg = processor_.runtimeConfig();
    const int configuredTrialDays = std::max(0, cfg.licensingUi.trialDays);

    licensing::LicenseContext ctx{
        cfg.pluginName.toRawUTF8(),
        cfg.companyName.toRawUTF8(),
        "",
        "1.0.0"
    };
    licensing::LicenseState hookState{};
    if (licensing::invokeOnStateQuery(ctx, hookState)) {
        if (hookState.statusCode != 0)
            authorized_ = hookState.authorized;
    }

    if (!authorized_ && configuredTrialDays > 0 && trialStartEpochSec_ > 0) {
        const int64_t elapsedSec = std::max<int64_t>(0, nowEpochSeconds() - trialStartEpochSec_);
        const int elapsedDays = static_cast<int>(elapsedSec / 86400);
        trialDaysRemaining_ = std::max(0, configuredTrialDays - elapsedDays);
        trialActive_ = (trialDaysRemaining_ > 0);
    } else if (!authorized_ && configuredTrialDays > 0) {
        trialDaysRemaining_ = configuredTrialDays;
        trialActive_ = false;
    } else {
        trialDaysRemaining_ = 0;
        trialActive_ = false;
    }

    if (authorized_) {
        statusLabel_.setText("Licensed (" + storedKeyMasked_ + ")", juce::dontSendNotification);
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xff4ade80u));
    } else if (trialActive_) {
        statusLabel_.setText("Trial active — " + juce::String(trialDaysRemaining_) + " day(s) remaining.",
                             juce::dontSendNotification);
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xfffbbf24u));
    } else if (configuredTrialDays > 0 && trialStartEpochSec_ > 0) {
        statusLabel_.setText("Trial expired. Please activate a valid license key.", juce::dontSendNotification);
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xfff87171u));
    } else {
        statusLabel_.setText("Not yet activated.", juce::dontSendNotification);
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xffcbd5e1u));
    }

    activateBtn_.setVisible(!authorized_);
    deactivateBtn_.setVisible(authorized_);
    importKeyBtn_.setVisible(!authorized_ && cfg.licensingUi.allowOfflineKeyFile);
    trialBtn_.setVisible(!authorized_ && configuredTrialDays > 0 && (trialStartEpochSec_ == 0 || trialActive_));
    trialBtn_.setButtonText(trialStartEpochSec_ == 0
                                ? ("Start " + juce::String(configuredTrialDays) + "-Day Trial")
                                : ("Continue Trial (" + juce::String(trialDaysRemaining_) + "d)"));
    resized();
    if (onStateChanged)
        onStateChanged();
}

juce::String LicenseOverlayComponent::badgeText() const
{
    if (authorized_)
        return "Licensed";
    if (trialActive_)
        return "Trial (" + juce::String(trialDaysRemaining_) + "d)";
    return "Unlock";
}

void LicenseOverlayComponent::applyActivationJsonResult(const juce::String& trimmedKey,
                                                        const juce::String& email,
                                                        bool postOk,
                                                        const std::string& respBody,
                                                        const std::string& err)
{
    if (!postOk) {
        statusLabel_.setText(err, juce::dontSendNotification);
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xfff87171u));
        return;
    }
    try {
        const auto rj = nlohmann::json::parse(respBody);
        const bool ok = rj.is_object() && rj.value("authorized", false);
        if (!ok) {
            const std::string msg = rj.is_object()
                ? rj.value("message", std::string("License key rejected by server."))
                : std::string("Invalid activation server response.");
            statusLabel_.setText(msg, juce::dontSendNotification);
            statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xfff87171u));
            return;
        }
    } catch (...) {
        statusLabel_.setText("Invalid JSON response from activation server.", juce::dontSendNotification);
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xfff87171u));
        return;
    }

    authorized_ = true;
    storedEmail_ = email;
    storedKeyRaw_ = trimmedKey;
    storedKeyMasked_ = maskKey(trimmedKey);
    saveLocalState();
    const juce::String keepRaw = storedKeyRaw_;
    refreshState();
    if (authorized_)
        storedKeyRaw_ = keepRaw;
}

void LicenseOverlayComponent::finishDeactivationUi()
{
    authorized_ = false;
    storedEmail_.clear();
    storedKeyRaw_.clear();
    storedKeyMasked_.clear();
    saveLocalState();
    refreshState();
    statusLabel_.setText("License deactivated.", juce::dontSendNotification);
    statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xfffbbf24u));
}

void LicenseOverlayComponent::attemptActivateAsync(const juce::String& serialKey, const juce::String& email)
{
    if (networkBusy_)
        return;
    const auto trimmed = serialKey.trim();
    if (trimmed.length() < 8) {
        statusLabel_.setText("Please enter a valid license key (at least 8 characters).", juce::dontSendNotification);
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xfff87171u));
        return;
    }

    const auto& cfg = processor_.runtimeConfig();
    const std::string apiUrl = cfg.licensingUi.activationEndpointUrl;
    if (!httpPostOverride_ && !apiUrl.empty() && cfg.enableNetworking) {
        std::string versionStr = "1.0.0";
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (!processor_.patchDocument().exportConfig().version.empty())
                versionStr = processor_.patchDocument().exportConfig().version;
        }
        const nlohmann::json reqBody = {
            {"action", "activate"},
            {"key", trimmed.toStdString()},
            {"email", email.toStdString()},
            {"plugin", cfg.pluginName.toStdString()},
            {"company", cfg.companyName.toStdString()},
            {"version", versionStr}
        };
        const std::string bodyStr = reqBody.dump();
        setNetworkBusy(true);
        statusLabel_.setText("Contacting activation server...", juce::dontSendNotification);
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xff38bdf8u));

        juce::Component::SafePointer<LicenseOverlayComponent> safeThis(this);
        auto cancel = cancelFlag_;
        std::thread([safeThis, cancel, apiUrl, bodyStr, trimmed, email]() {
            std::string respBody;
            std::string err;
            bool postOk = false;
            try {
                postOk = defaultHttpsPostJson(apiUrl, bodyStr, respBody, err);
            } catch (...) {
                postOk = false;
                err = "Unexpected networking error.";
            }
            if (cancel->load(std::memory_order_acquire))
                return;
            if (juce::MessageManager::getInstanceWithoutCreating() != nullptr) {
                juce::MessageManager::callAsync([safeThis, cancel, trimmed, email, postOk, respBody = std::move(respBody), err = std::move(err)]() {
                    if (!safeThis || cancel->load(std::memory_order_acquire))
                        return;
                    safeThis->setNetworkBusy(false);
                    safeThis->applyActivationJsonResult(trimmed, email, postOk, respBody, err);
                });
            }
        }).detach();
        return;
    }

    (void)attemptActivate(trimmed, email);
}

bool LicenseOverlayComponent::attemptActivate(const juce::String& serialKey, const juce::String& email)
{
    const auto trimmed = serialKey.trim();
    if (trimmed.length() < 8) {
        statusLabel_.setText("Please enter a valid license key (at least 8 characters).", juce::dontSendNotification);
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xfff87171u));
        return false;
    }

    const auto& cfg = processor_.runtimeConfig();
    const std::string& apiUrl = cfg.licensingUi.activationEndpointUrl;
    if (!apiUrl.empty() && (cfg.enableNetworking || httpPostOverride_)) {
        std::string versionStr = "1.0.0";
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (!processor_.patchDocument().exportConfig().version.empty())
                versionStr = processor_.patchDocument().exportConfig().version;
        }
        const nlohmann::json reqBody = {
            {"action", "activate"},
            {"key", trimmed.toStdString()},
            {"email", email.toStdString()},
            {"plugin", cfg.pluginName.toStdString()},
            {"company", cfg.companyName.toStdString()},
            {"version", versionStr}
        };
        std::string respBody, err;
        const bool postOk = postLicensingJson(apiUrl, reqBody.dump(), respBody, err);
        applyActivationJsonResult(trimmed, email, postOk, respBody, err);
        return authorized_;
    } else {
        std::string bundleIdStr;
        std::string versionStr = "1.0.0";
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            bundleIdStr = processor_.patchDocument().exportConfig().bundleId;
            if (!processor_.patchDocument().exportConfig().version.empty())
                versionStr = processor_.patchDocument().exportConfig().version;
        }
        licensing::LicenseContext ctx{
            cfg.pluginName.toRawUTF8(),
            cfg.companyName.toRawUTF8(),
            bundleIdStr.c_str(),
            versionStr.c_str()
        };
        licensing::LicenseState st{};
        const bool ok = licensing::invokeOnActivate(ctx, trimmed.toRawUTF8(), email.toRawUTF8(), st) && st.authorized;
        if (!ok) {
            const juce::String msg = (st.statusMessage && st.statusMessage[0] != '\0')
                                   ? juce::String(st.statusMessage)
                                   : "License key rejected.";
            statusLabel_.setText(msg, juce::dontSendNotification);
            statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xfff87171u));
            return false;
        }
    }

    authorized_ = true;
    storedEmail_ = email;
    storedKeyRaw_ = trimmed;
    storedKeyMasked_ = maskKey(trimmed);
    saveLocalState();
    const juce::String keepRaw = storedKeyRaw_;
    refreshState();
    if (authorized_)
        storedKeyRaw_ = keepRaw;
    return true;
}

void LicenseOverlayComponent::deactivateLicenseAsync()
{
    if (networkBusy_ || !authorized_)
        return;

    const auto& cfg = processor_.runtimeConfig();
    const std::string apiUrl = cfg.licensingUi.activationEndpointUrl;
    if (!httpPostOverride_ && !apiUrl.empty() && cfg.enableNetworking && isHttpsUrl(apiUrl)) {
        std::string versionStr = "1.0.0";
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (!processor_.patchDocument().exportConfig().version.empty())
                versionStr = processor_.patchDocument().exportConfig().version;
        }
        const nlohmann::json reqBody = {
            {"action", "deactivate"},
            {"key", storedKeyRaw_.toStdString()},
            {"email", storedEmail_.toStdString()},
            {"plugin", cfg.pluginName.toStdString()},
            {"company", cfg.companyName.toStdString()},
            {"version", versionStr}
        };
        const std::string bodyStr = reqBody.dump();
        setNetworkBusy(true);
        statusLabel_.setText("Deactivating license...", juce::dontSendNotification);
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xff38bdf8u));

        juce::Component::SafePointer<LicenseOverlayComponent> safeThis(this);
        auto cancel = cancelFlag_;
        std::thread([safeThis, cancel, apiUrl, bodyStr]() {
            std::string respBody;
            std::string err;
            try {
                (void)defaultHttpsPostJson(apiUrl, bodyStr, respBody, err);
            } catch (...) {
            }
            if (cancel->load(std::memory_order_acquire))
                return;
            if (juce::MessageManager::getInstanceWithoutCreating() != nullptr) {
                juce::MessageManager::callAsync([safeThis, cancel]() {
                    if (!safeThis || cancel->load(std::memory_order_acquire))
                        return;
                    safeThis->setNetworkBusy(false);
                    safeThis->finishDeactivationUi();
                });
            }
        }).detach();
        return;
    }

    (void)deactivateLicense();
}

bool LicenseOverlayComponent::deactivateLicense()
{
    if (!authorized_)
        return false;

    const auto& cfg = processor_.runtimeConfig();
    const std::string& apiUrl = cfg.licensingUi.activationEndpointUrl;
    if (!apiUrl.empty() && (cfg.enableNetworking || httpPostOverride_) && isHttpsUrl(apiUrl)) {
        std::string versionStr = "1.0.0";
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (!processor_.patchDocument().exportConfig().version.empty())
                versionStr = processor_.patchDocument().exportConfig().version;
        }
        const nlohmann::json reqBody = {
            {"action", "deactivate"},
            {"key", storedKeyRaw_.toStdString()},
            {"email", storedEmail_.toStdString()},
            {"plugin", cfg.pluginName.toStdString()},
            {"company", cfg.companyName.toStdString()},
            {"version", versionStr}
        };
        std::string respBody, err;
        (void)postLicensingJson(apiUrl, reqBody.dump(), respBody, err);
    }

    finishDeactivationUi();
    return true;
}

bool LicenseOverlayComponent::continueTrial()
{
    const int configuredTrialDays = std::max(0, processor_.runtimeConfig().licensingUi.trialDays);
    if (configuredTrialDays <= 0)
        return false;
    if (trialStartEpochSec_ == 0) {
        trialStartEpochSec_ = nowEpochSeconds();
        saveLocalState();
    }
    refreshState();
    return trialActive_;
}

bool LicenseOverlayComponent::importKeyFile(const std::filesystem::path& filePath)
{
    if (!processor_.runtimeConfig().licensingUi.allowOfflineKeyFile)
        return false;
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs) {
        statusLabel_.setText("Could not open license file.", juce::dontSendNotification);
        return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    const std::string raw = ss.str();
    try {
        const auto j = nlohmann::json::parse(raw);
        if (j.is_object() && j.contains("key")) {
            return attemptActivate(j.value("key", std::string{}), j.value("email", std::string{}));
        }
    } catch (...) {
    }
    return attemptActivate(juce::String(raw).trim(), emailEditor_.getText().trim());
}

void LicenseOverlayComponent::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xd9070b14u));
    const auto card = getLocalBounds().withSizeKeepingCentre(std::min(460, getWidth() - 40),
                                                              std::min(316, getHeight() - 40)).toFloat();
    g.setColour(juce::Colour(0xff111827u));
    g.fillRoundedRectangle(card, 12.0f);
    g.setColour(juce::Colour(0xff38bdf8u).withAlpha(0.35f));
    g.drawRoundedRectangle(card.reduced(0.5f), 12.0f, 1.2f);
}

void LicenseOverlayComponent::resized()
{
    auto card = getLocalBounds().withSizeKeepingCentre(std::min(460, getWidth() - 40),
                                                       std::min(316, getHeight() - 40)).reduced(24, 20);
    auto top = card.removeFromTop(30);
    closeBtn_.setBounds(top.removeFromRight(62));
    titleLabel_.setBounds(top);
    card.removeFromTop(4);
    subtitleLabel_.setBounds(card.removeFromTop(22));
    card.removeFromTop(14);
    emailEditor_.setBounds(card.removeFromTop(30));
    card.removeFromTop(8);
    serialEditor_.setBounds(card.removeFromTop(30));
    card.removeFromTop(14);

    auto row1 = card.removeFromTop(32);
    if (authorized_) {
        deactivateBtn_.setBounds(row1.removeFromLeft(160));
    } else {
        activateBtn_.setBounds(row1.removeFromLeft(140));
        row1.removeFromLeft(8);
        if (importKeyBtn_.isVisible())
            importKeyBtn_.setBounds(row1.removeFromLeft(140));
    }

    card.removeFromTop(10);
    auto row2 = card.removeFromTop(28);
    if (trialBtn_.isVisible()) {
        trialBtn_.setBounds(row2.removeFromLeft(170));
        row2.removeFromLeft(8);
    }
    if (purchaseBtn_.isVisible())
        purchaseBtn_.setBounds(row2.removeFromLeft(140));

    card.removeFromTop(12);
    statusLabel_.setBounds(card.removeFromTop(24));
}

} // namespace plugit::runtime
