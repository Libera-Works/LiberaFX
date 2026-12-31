Native test registration (#238)

Core/CMakeLists.txt includes every *.cmake file in this folder when LIBERAFX_BUILD_TESTS is ON.
Each file registers the native tests (add_executable, add_test, set_tests_properties) of one feature
of Tools/test-features.json and is named after that feature's id. The feature has the file, its tests and
the sources it names without a list (Tools/liberatools/native_tests.py). Tools/Select-Tests.py therefore selects only that feature's tests (and the smoke tests of the
features that depend on it) when a registration changes, instead of every suite, which is what a change
to Core/CMakeLists.txt itself selects.

Adding a native test:
- Put the test source in Core/tests/ and register it in Core/tests/cmake/<feature>.cmake.
- The feature is the one that owns the test's source. A feature that wants a test of another one lists its
  name under tests.ctest in Tools/test-features.json. Nothing else is written there.
- A new feature gets a new file here (the folder is globbed with
  CONFIGURE_DEPENDS, so the build picks a new file up without editing Core/CMakeLists.txt).

shared.cmake holds tests that no feature lists yet (JSON, frame inputs, several C ABI tests). It is in
the ownership "everything" list, so changing it runs every ctest. Move a test out of it once a feature
lists the test.

Files are included in alphabetical order inside the LIBERAFX_BUILD_TESTS block, with the same variables
(LIBERAFX_RUNTIME_FIXTURE_ROOT, LIBERAFX_BUILD_INTEROP, LIBERAFX_CXX_STANDARD) and source directory as
Core/CMakeLists.txt. Keep a test's add_test and set_tests_properties in the same file.

A test that reads compiler fixtures (registered with LIBERAFX_RUNTIME_FIXTURE_ROOT, in an
if(LIBERAFX_RUNTIME_FIXTURE_ROOT) block, or exiting 77 without them) is listed in the file's
liberafx_fixture_tests(...), which gives it the ctest label fixture (#255). Select-Tests runs those in
native-fixture-ctest, configured with the regenerated fixtures, and native-ctest leaves them out; a skip
fails either suite, and Tools/Test-TestSelection.py fails on an unlabelled fixture test.
CI's ASan step runs ctest -L fixture too (#260), so the label also puts a test under AddressSanitizer.
