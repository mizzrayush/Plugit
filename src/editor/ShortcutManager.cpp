#include "plugit/editor/ShortcutManager.h"
#include <algorithm>
#include <cctype>
#include <sstream>

namespace plugit::editor {

namespace {

std::string trimLower(std::string s)
{
    auto isSp = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && isSp(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && isSp(static_cast<unsigned char>(s.back()))) s.pop_back();
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

ShortcutManager::ShortcutManager()
{
    specs_ = {
        // File
        {"file.new",             "File", "New Project...",                  "ctrl + N", false},
        {"file.open",            "File", "Open...",                         "ctrl + O", false},
        {"file.save",            "File", "Save",                            "ctrl + S", false},
        {"file.save_as",         "File", "Save As...",                      "ctrl + shift + S", false},
        {"file.import_modules",  "File", "Import Modules...",               "ctrl + shift + I", true},
        {"file.prev_preset",     "File", "Previous Preset (Perform)",       "ctrl + shift + Left", false},
        {"file.next_preset",     "File", "Next Preset (Perform)",           "ctrl + shift + Right", false},
        // Edit
        {"edit.undo",            "Edit", "Undo",                            "ctrl + Z", true},
        {"edit.redo",            "Edit", "Redo",                            "ctrl + Y", true},
        {"edit.cut",             "Edit", "Cut Selected Graph Nodes",        "ctrl + X", true},
        {"edit.copy",            "Edit", "Copy Selected Graph Nodes",       "ctrl + C", true},
        {"edit.paste",           "Edit", "Paste Graph Nodes",               "ctrl + V", true},
        {"edit.duplicate",       "Edit", "Duplicate Current Selection",     "ctrl + D", true},
        {"edit.select_all",      "Edit", "Select All Graph Nodes",          "ctrl + A", true},
        {"edit.find_node",       "Edit", "Find Node...",                    "ctrl + F", true},
        {"edit.delete",          "Edit", "Delete Current Selection",        "Delete", true},
        {"edit.frame_selection", "Edit", "Frame Selection",                 "ctrl + shift + F", true},
        // Nodes & Graph
        {"graph.rename",         "Nodes & Graph", "Rename Selected Node",   "ctrl + R", true},
        {"graph.group_subgraph", "Nodes & Graph", "Group to Subgraph",      "ctrl + G", true},
        {"graph.group_module",   "Nodes & Graph", "Group to Module",        "ctrl + shift + G", true},
        {"graph.enter",          "Nodes & Graph", "Enter Subgraph / Module","Return", true},
        {"graph.bypass",         "Nodes & Graph", "Toggle Bypass",          "B", true},
        {"graph.compact",        "Nodes & Graph", "Compact Selected",       "ctrl + K", true},
        {"graph.expand",         "Nodes & Graph", "Expand Selected",        "ctrl + shift + K", true},
        {"graph.show_ui_only",   "Nodes & Graph", "Show UI Only / Params",  "ctrl + U", true},
        {"graph.hide_unconn",    "Nodes & Graph", "Hide Unconnected",       "H", true},
        {"graph.fit_view",       "Nodes & Graph", "Fit Selection / Graph",  "F", true},
        {"graph.straighten",     "Nodes & Graph", "Straighten Cables",      "Q", true},
        {"graph.auto_layout",    "Nodes & Graph", "Auto Layout",            "ctrl + shift + L", true},
        // Align & Distribute
        {"align.left",           "Align & Distribute", "Align Left",        "ctrl + alt + Left", true},
        {"align.right",          "Align & Distribute", "Align Right",       "ctrl + alt + Right", true},
        {"align.top",            "Align & Distribute", "Align Top",         "ctrl + alt + Up", true},
        {"align.bottom",         "Align & Distribute", "Align Bottom",      "ctrl + alt + Down", true},
        {"align.center_h",       "Align & Distribute", "Align Centre (V)",  "ctrl + alt + H", true},
        {"align.center_v",       "Align & Distribute", "Align Middle (H)",  "ctrl + alt + V", true},
        {"align.dist_h",         "Align & Distribute", "Distribute Horizontally", "ctrl + shift + alt + H", true},
        {"align.dist_v",         "Align & Distribute", "Distribute Vertically",   "ctrl + shift + alt + V", true},
        {"align.dist_h_top",     "Align & Distribute", "Distribute H + Align Top",  "ctrl + shift + H", true},
        {"align.dist_v_left",    "Align & Distribute", "Distribute V + Align Left", "ctrl + shift + V", true},
        // View & Zoom
        {"view.perform",         "View", "Toggle Perform Mode",             "ctrl + P", false},
        {"view.explorer",        "View", "Show Explorer",                   "ctrl + alt + E", true},
        {"view.inspector",       "View", "Show Inspector",                  "ctrl + I", true},
        {"view.front_panel",     "View", "Show Front Panel",                "ctrl + alt + P", true},
        {"view.only_front_panel","View", "Show Only Front Panel",           "ctrl + alt + W", true},
        {"view.settings",        "View", "Open Settings",                   "ctrl + ,", false},
        {"view.zoom_in",         "View", "Zoom In",                         "ctrl + =", true},
        {"view.zoom_out",        "View", "Zoom Out",                        "ctrl + -", true},
        {"view.zoom_reset",      "View", "Reset Zoom to 100%",              "ctrl + 0", true},
        {"view.graph_grid",      "View", "Show Graph Grid & Snap",          "ctrl + alt + G", true},
        {"view.panel_grid",      "View", "Show Front Panel Grid & Snap",    "ctrl + shift + alt + G", true},
        {"view.perf_stats",      "View", "Show Performance Stats",          "ctrl + alt + T", true},
        {"view.node_cpu",        "View", "Show Node CPU",                   "ctrl + alt + C", true},
        {"view.minimap",         "View", "Show Mini Map",                   "ctrl + shift + alt + M", true},
        {"view.wires_on_top",    "View", "Wires on Top of Nodes",           "ctrl + shift + W", true},
        {"view.undo_history",    "View", "Show Undo History Drawer",        "ctrl + alt + Z", true},
        {"view.lab",             "View", "Show The Lab Drawer",             "ctrl + alt + L", true},
        {"view.modules",         "View", "Show Modules Drawer",             "ctrl + alt + O", true},
        {"view.assist",          "View", "Show AI Assist Drawer",           "ctrl + alt + A", true},
        {"view.node_help",       "View", "Open Node Help",                  "F1", false},
    };
    resetAllToDefaults();
}

const ShortcutCommandSpec* ShortcutManager::findSpec(const std::string& commandId) const noexcept
{
    for (const auto& s : specs_) {
        if (s.id == commandId) return &s;
    }
    return nullptr;
}

void ShortcutManager::resetAllToDefaults()
{
    activeBindings_.clear();
    for (const auto& s : specs_)
        activeBindings_[s.id] = s.defaultBinding;
}

void ShortcutManager::loadOverrides(const std::unordered_map<std::string, std::string>& customMap)
{
    resetAllToDefaults();
    for (const auto& [id, binding] : customMap) {
        if (findSpec(id) != nullptr)
            activeBindings_[id] = binding;
    }
}

std::unordered_map<std::string, std::string> ShortcutManager::exportOverrides() const
{
    std::unordered_map<std::string, std::string> out;
    for (const auto& s : specs_) {
        const auto it = activeBindings_.find(s.id);
        const std::string cur = (it != activeBindings_.end()) ? it->second : s.defaultBinding;
        if (cur != s.defaultBinding)
            out[s.id] = cur;
    }
    return out;
}

std::string ShortcutManager::bindingFor(const std::string& commandId) const
{
    if (const auto it = activeBindings_.find(commandId); it != activeBindings_.end())
        return it->second;
    if (const auto* s = findSpec(commandId))
        return s->defaultBinding;
    return {};
}

juce::KeyPress ShortcutManager::keyPressFor(const std::string& commandId) const
{
    return parseBinding(bindingFor(commandId));
}

ShortcutLearnResult ShortcutManager::assignBinding(const std::string& commandId, const juce::KeyPress& kp)
{
    return assignBindingString(commandId, formatKeyPress(kp));
}

ShortcutLearnResult ShortcutManager::assignBindingString(const std::string& commandId, const std::string& bindingStr)
{
    ShortcutLearnResult res;
    if (findSpec(commandId) == nullptr || bindingStr.empty())
        return res;

    const auto targetKp = parseBinding(bindingStr);
    if (!targetKp.isValid())
        return res;

    const std::string canonical = formatKeyPress(targetKp);
    for (const auto& s : specs_) {
        if (s.id == commandId) continue;
        const auto existingKp = parseBinding(bindingFor(s.id));
        if (existingKp.isValid() && keyPressMatches(existingKp, targetKp)) {
            activeBindings_[s.id].clear();
            res.movedFromCommandId = s.id;
            res.movedFromLabel = s.label;
            break;
        }
    }

    activeBindings_[commandId] = canonical;
    res.changed = true;
    res.bindingText = canonical;
    return res;
}

void ShortcutManager::clearBinding(const std::string& commandId)
{
    if (findSpec(commandId) != nullptr)
        activeBindings_[commandId].clear();
}

std::string ShortcutManager::resolveCommand(const juce::KeyPress& kp, bool isPerformMode) const
{
    if (!kp.isValid()) return {};
    for (const auto& s : specs_) {
        if (isPerformMode && s.editModeOnly) continue;
        const auto bound = keyPressFor(s.id);
        if (bound.isValid() && keyPressMatches(bound, kp))
            return s.id;
    }
    return {};
}

std::string ShortcutManager::formatKeyPress(const juce::KeyPress& kp)
{
    if (!kp.isValid()) return {};
    std::string out;
    const auto mods = kp.getModifiers();
    if (mods.isCommandDown() || mods.isCtrlDown()) out += "ctrl + ";
    if (mods.isShiftDown()) out += "shift + ";
    if (mods.isAltDown()) out += "alt + ";

    const int code = kp.getKeyCode();
    if (code == juce::KeyPress::deleteKey) out += "Delete";
    else if (code == juce::KeyPress::backspaceKey) out += "Backspace";
    else if (code == juce::KeyPress::returnKey) out += "Return";
    else if (code == juce::KeyPress::escapeKey) out += "Esc";
    else if (code == juce::KeyPress::tabKey) out += "Tab";
    else if (code == juce::KeyPress::spaceKey) out += "Space";
    else if (code == juce::KeyPress::leftKey) out += "Left";
    else if (code == juce::KeyPress::rightKey) out += "Right";
    else if (code == juce::KeyPress::upKey) out += "Up";
    else if (code == juce::KeyPress::downKey) out += "Down";
    else if (code >= juce::KeyPress::F1Key && code <= juce::KeyPress::F12Key)
        out += "F" + std::to_string(1 + (code - juce::KeyPress::F1Key));
    else if (code >= 'a' && code <= 'z')
        out += static_cast<char>(std::toupper(code));
    else if (code >= 33 && code <= 126)
        out += static_cast<char>(code);
    else
        out += kp.getTextDescription().toStdString();
    return out;
}

juce::KeyPress ShortcutManager::parseBinding(const std::string& text)
{
    if (text.empty()) return {};
    int modFlags = 0;
    std::string keyToken;
    std::stringstream ss(text);
    std::string part;
    std::string trimmedText = trimLower(text);
    const bool endsWithPlusKey = (trimmedText == "+")
        || (trimmedText.size() >= 2 && trimmedText.back() == '+'
            && (trimmedText[trimmedText.size() - 2] == '+' || std::isspace(static_cast<unsigned char>(trimmedText[trimmedText.size() - 2]))));
    while (std::getline(ss, part, '+')) {
        const auto low = trimLower(part);
        if (low.empty()) continue;
        if (low == "ctrl" || low == "cmd" || low == "command" || low == "ctrl/cmd")
            modFlags |= juce::ModifierKeys::commandModifier;
        else if (low == "shift")
            modFlags |= juce::ModifierKeys::shiftModifier;
        else if (low == "alt" || low == "opt" || low == "option")
            modFlags |= juce::ModifierKeys::altModifier;
        else
            keyToken = low;
    }
    if (keyToken.empty() && endsWithPlusKey)
        keyToken = "+";
    if (keyToken.empty()) return {};

    int code = 0;
    if (keyToken == "delete" || keyToken == "del") code = juce::KeyPress::deleteKey;
    else if (keyToken == "backspace") code = juce::KeyPress::backspaceKey;
    else if (keyToken == "return" || keyToken == "enter") code = juce::KeyPress::returnKey;
    else if (keyToken == "esc" || keyToken == "escape") code = juce::KeyPress::escapeKey;
    else if (keyToken == "tab") code = juce::KeyPress::tabKey;
    else if (keyToken == "space") code = juce::KeyPress::spaceKey;
    else if (keyToken == "left") code = juce::KeyPress::leftKey;
    else if (keyToken == "right") code = juce::KeyPress::rightKey;
    else if (keyToken == "up") code = juce::KeyPress::upKey;
    else if (keyToken == "down") code = juce::KeyPress::downKey;
    else if (keyToken.size() >= 2 && keyToken[0] == 'f' && std::isdigit(static_cast<unsigned char>(keyToken[1]))) {
        const int fNum = std::atoi(keyToken.c_str() + 1);
        if (fNum >= 1 && fNum <= 12) code = juce::KeyPress::F1Key + (fNum - 1);
    } else if (keyToken.size() == 1) {
        const char ch = keyToken[0];
        code = (ch >= 'a' && ch <= 'z') ? std::toupper(static_cast<unsigned char>(ch)) : static_cast<unsigned char>(ch);
    }
    if (code == 0) return {};
    return juce::KeyPress(code, juce::ModifierKeys(modFlags), 0);
}

bool ShortcutManager::keyPressMatches(const juce::KeyPress& a, const juce::KeyPress& b)
{
    if (!a.isValid() || !b.isValid()) return false;
    const auto ma = a.getModifiers();
    const auto mb = b.getModifiers();
    const bool cmdA = (ma.isCommandDown() || ma.isCtrlDown());
    const bool cmdB = (mb.isCommandDown() || mb.isCtrlDown());
    if (cmdA != cmdB) return false;
    if (ma.isAltDown() != mb.isAltDown()) return false;

    auto isPlusOrEq = [](int c) -> bool {
        return c == '+' || c == '=' || c == juce::KeyPress::numberPadAdd;
    };
    const int ca = a.getKeyCode();
    const int cb = b.getKeyCode();
    if (cmdA && isPlusOrEq(ca) && isPlusOrEq(cb))
        return true; // Allow Ctrl++ / Ctrl+= / Ctrl+Shift+= / Ctrl+NumPad+ on US & ISO layouts

    if (ma.isShiftDown() != mb.isShiftDown()) return false;

    auto normCode = [](int c) -> int {
        if (c >= 'a' && c <= 'z') return std::toupper(c);
        if (c == '+') return '=';
        return c;
    };
    return normCode(ca) == normCode(cb);
}

} // namespace plugit::editor
