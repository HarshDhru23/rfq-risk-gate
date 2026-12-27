// Linked only into the allocation probe. Both stores use ordinary scalar new.
#include <cstddef>
#include <cstdlib>
#include <new>

namespace bench {
std::size_t allocations{};
}

void* operator new(std::size_t size) {
    if (auto p = std::malloc(size ? size : 1)) {
        ++bench::allocations;
        return p;
    }
    throw std::bad_alloc();
}

void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
