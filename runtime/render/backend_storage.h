#pragma once
#include <memory>
#include <utility>

namespace fo2render {
// Each target defines these in its backend. Shared CPU descriptions know
// neither the native handles nor how to destroy them.
struct GPUBuffer;
struct GPUImage;
struct GPUShader;
struct ShaderCode;

// A copy describes a new resource. Sharing the resource itself (e.g. a
// queued draw) retains its allocation. Moving transfers that allocation.
template<class T> class BackendStorage {
    std::shared_ptr<T> value;
public:
    BackendStorage() = default;
    BackendStorage(const BackendStorage&) noexcept {}
    BackendStorage& operator=(const BackendStorage& other) noexcept {
        if (this != &other) value.reset();
        return *this;
    }
    BackendStorage(BackendStorage&&) noexcept = default;
    BackendStorage& operator=(BackendStorage&&) noexcept = default;

    const std::shared_ptr<T>& get() const noexcept { return value; }
    void set(std::shared_ptr<T> next) noexcept { value = std::move(next); }
    void reset() noexcept { value.reset(); }
};
}
