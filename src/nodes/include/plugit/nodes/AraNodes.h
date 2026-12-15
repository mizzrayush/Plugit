#pragma once
#include "plugit/core/ara/AraSharedClipStore.h"
#include <string_view>

namespace plugit::nodes {

class AraNodeInterface {
public:
    virtual ~AraNodeInterface() = default;
    virtual void setSharedClipStore(core::ara::AraSharedClipStore* store) noexcept = 0;
    [[nodiscard]] virtual core::ara::AraSharedClipStore* sharedClipStore() const noexcept = 0;
    virtual void setAraClipId(std::string_view clipId) = 0;
    [[nodiscard]] virtual std::string_view araClipId() const noexcept = 0;
};

} // namespace plugit::nodes
