#pragma once
#include <cstddef>
#include <cstring>
#include <vector>

namespace copvr {
class ExactVertexUpload {
    std::vector<unsigned char> bytes_;
public:
    enum Result { Failed, Uploaded, Reused };
    template<class Upload>
    Result update(const void* data, std::size_t size, Upload upload) {
        if (!data || !size) return Failed;
        if (bytes_.size() == size && std::memcmp(bytes_.data(), data, size) == 0)
            return Reused;
        if (!upload(data, size)) return Failed;
        const auto* begin = static_cast<const unsigned char*>(data);
        bytes_.assign(begin, begin + size);
        return Uploaded;
    }
    void reset() { std::vector<unsigned char>().swap(bytes_); }
};
}
