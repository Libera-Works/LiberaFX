// Linked into every native test executable (Core/CMakeLists.txt): a failed check or a debug-CRT assert
// prints to stderr and ends the process instead of opening a modal dialog. Without it a failing Debug test
// waits on "abort() has been called" until someone closes the dialog, and ctest shows it only at its timeout.
#if defined(_MSC_VER)
#include <crtdbg.h>
#include <cstdlib>
#include <initializer_list>

namespace liberafx::test_no_error_dialogs
{
inline int install() noexcept
{
    _set_error_mode(_OUT_TO_STDERR); // assert() of a Release CRT
    for (const auto kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT})
    {
        _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
    }
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    return 0;
}
const int kLbInstalled = install();
} // namespace liberafx::test_no_error_dialogs
#endif
