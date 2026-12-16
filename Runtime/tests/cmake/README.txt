Native test registration (#238)

Runtime/CMakeLists.txt includes every *.cmake file in this folder when LIBERAFX_BUILD_TESTS is ON.
Each file registers the native tests (add_executable, add_test, set_tests_properties) of one feature
of Tools/test-features.json and is named after that feature's id; the feature lists the file in its
paths. Tools/Select-Tests.ps1 therefore selects only that feature's tests (and the smoke tests of the
features that depend on it) when a registration changes, instead of every suite, which is what a change
to Runtime/CMakeLists.txt itself selects.

Adding a native test:
- Put the test source in Runtime/tests/ and register it in Runtime/tests/cmake/<feature>.cmake.
- List the test name under that feature's tests.ctest in Tools/test-features.json.
- A new feature gets a new file here and the path in its feature entry (the folder is globbed with
  CONFIGURE_DEPENDS, so the build picks a new file up without editing Runtime/CMakeLists.txt).

shared.cmake holds tests that no feature lists yet (JSON, frame inputs, several C ABI tests). It is in
the ownership "everything" list, so changing it runs every ctest. Move a test out of it once a feature
lists the test.

Files are included in alphabetical order inside the LIBERAFX_BUILD_TESTS block, with the same variables
(LIBERAFX_RUNTIME_FIXTURE_ROOT, LIBERAFX_BUILD_INTEROP, LIBERAFX_CXX_STANDARD) and source directory as
Runtime/CMakeLists.txt. Keep a test's add_test and set_tests_properties in the same file.

A test that reads compiler fixtures (registered with LIBERAFX_RUNTIME_FIXTURE_ROOT, in an
if(LIBERAFX_RUNTIME_FIXTURE_ROOT) block, or exiting 77 without them) is listed in the file's
liberafx_fixture_tests(...), which gives it the ctest label fixture (#255). Select-Tests runs those in
native-fixture-ctest, configured with the regenerated fixtures, and native-ctest leaves them out; a skip
fails either suite, and Tools/Test-TestSelection.ps1 fails on an unlabelled fixture test.
CI's ASan step runs ctest -L fixture too (#260), so the label also puts a test under AddressSanitizer.
