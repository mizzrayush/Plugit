#pragma once
#include <juce_graphics/juce_graphics.h>
#include <mutex>
#include <string>
#include <unordered_map>

namespace plugit::runtime {

/**
 * @brief Thread-safe image asset cache for Image, FilmStrip, FileDrop & Background front-panel widgets.
 */
class WidgetImageCache {
public:
    static WidgetImageCache& instance()
    {
        static WidgetImageCache inst;
        return inst;
    }

    [[nodiscard]] juce::Image getImage(const std::string& path)
    {
        if (path.empty()) return {};
        const juce::File f(path);
        if (!f.existsAsFile()) return {};
        const int64_t modMs = f.getLastModificationTime().toMilliseconds();

        std::lock_guard<std::mutex> lock(mutex_);
        if (auto it = entries_.find(path); it != entries_.end() && it->second.modMs == modMs)
            return it->second.image;

        juce::Image loaded = juce::ImageFileFormat::loadFrom(f);
        entries_[path] = Entry{loaded, modMs};
        return loaded;
    }

    void clear()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        entries_.clear();
    }

private:
    struct Entry {
        juce::Image image;
        int64_t modMs = 0;
    };
    std::mutex mutex_;
    std::unordered_map<std::string, Entry> entries_;
};

} // namespace plugit::runtime
