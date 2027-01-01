#pragma once
// A Debug build on Windows has the standard library's own checks: every container that is made or moves allocates one _Container_proxy. A test that
// counts allocations counts Core's, so it leaves these out (#636).
#include <cstddef>
#include <memory>

namespace liberafx::test_check
{
inline auto isOfTheLibrary([[maybe_unused]] std::size_t bytes) noexcept -> bool
{
#if defined(_ITERATOR_DEBUG_LEVEL) && _ITERATOR_DEBUG_LEVEL > 0
    return bytes == sizeof(std::_Container_proxy);
#else
    return false;
#endif
}
} // namespace liberafx::test_check
