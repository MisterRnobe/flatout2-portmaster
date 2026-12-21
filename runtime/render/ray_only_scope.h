#pragma once
namespace fo2render {
// The worker consumes the ray tag stored in each command. Nested commands
// restore their caller's tag, even on failure. No game-thread state is read.
class RayOnlyScope {
    inline static thread_local int current = 0;
    int previous;
public:
    explicit RayOnlyScope(int kind) noexcept : previous(current) {
        current = kind >= 0 && kind <= 2 ? kind : 0;
    }
    ~RayOnlyScope() { current = previous; }
    static int active() noexcept { return current; }
    RayOnlyScope(const RayOnlyScope&) = delete;
    RayOnlyScope& operator=(const RayOnlyScope&) = delete;
};
}
