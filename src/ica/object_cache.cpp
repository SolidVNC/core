// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "object_cache.h"

#include <algorithm>

#include "solidvnc/base/error.h"

namespace solidvnc::ica {

ObjectCache::ObjectCache(std::size_t capacity, BlockSize smallest)
    : unit_(static_cast<std::size_t>(smallest)), memory_(capacity), entries_(capacity / unit_),
      next_(capacity / static_cast<std::size_t>(BlockSize::Bytes2048)) {}

void ObjectCache::store(BlockSize block, std::span<const int> handles, const Object& object) {
    const auto size = static_cast<std::size_t>(block);
    const std::size_t blocks = memory_.size() / size;
    const auto correct = [&](int handle) {
        return handle >= 0 && static_cast<std::size_t>(handle) < blocks;
    };
    if (handles.empty() || !std::all_of(handles.begin(), handles.end(), correct) ||
        object.data.size() > handles.size() * size ||
        (handles.size() > 1 && block != BlockSize::Bytes2048)) {
        throw ProtocolError("The server used the cache in an incorrect way.");
    }
    for (std::size_t i = 0; i < handles.size(); ++i) {
        const std::size_t start = static_cast<std::size_t>(handles[i]) * size;
        const std::size_t done = std::min(i * size, object.data.size());
        std::copy_n(object.data.begin() + static_cast<std::ptrdiff_t>(done),
                    std::min(size, object.data.size() - done),
                    memory_.begin() + static_cast<std::ptrdiff_t>(start));
        // The objects that were in this block are not correct now.
        std::fill_n(entries_.begin() + static_cast<std::ptrdiff_t>(start / unit_), size / unit_,
                    Entry{});
        if (i + 1 < handles.size()) {
            next_[static_cast<std::size_t>(handles[i])] = static_cast<std::uint32_t>(handles[i + 1]);
        }
    }
    entries_[static_cast<std::size_t>(handles[0]) * size / unit_] = {
        object.tag, static_cast<std::uint32_t>(object.data.size()), true};
}

ObjectCache::Object ObjectCache::load(BlockSize block, int handle) const {
    const auto size = static_cast<std::size_t>(block);
    std::size_t start = static_cast<std::size_t>(handle) * size;
    if (handle < 0 || start >= memory_.size() || !entries_[start / unit_].used) {
        throw ProtocolError("The server used an object that is not in the cache.");
    }
    const Entry& entry = entries_[start / unit_];
    Object object{entry.tag, {}};
    object.data.reserve(entry.length);
    while (object.data.size() < entry.length) {
        const std::size_t count = std::min(size, entry.length - object.data.size());
        const auto from = memory_.begin() + static_cast<std::ptrdiff_t>(start);
        object.data.insert(object.data.end(), from, from + static_cast<std::ptrdiff_t>(count));
        // An object in more than one block always has the large block size.
        if (object.data.size() < entry.length) start = std::size_t{next_[start / size]} * size;
    }
    return object;
}

}  // namespace solidvnc::ica
