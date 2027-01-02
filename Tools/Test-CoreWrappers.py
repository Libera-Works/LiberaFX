#!/usr/bin/env python3
"""Tests Tools/Write-CoreWrappers.py (#647) on a small Core: where each wrapper goes, what it says, and every fault that --check names."""
import importlib.util
import tempfile
import unittest
from pathlib import Path

from liberatools.core_wrappers import CORE, PREVIEW_FOLDER, RUNTIME_FOLDER, sources_of, wrapper_of

TOOL = Path(__file__).resolve().parent / 'Write-CoreWrappers.py'
spec = importlib.util.spec_from_file_location('write_core_wrappers', TOOL)
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)

CMAKE = '''add_library(core Source/Vm/LbOne.cpp Source/PlanRun.cpp Source/Interop/LbInteropOne.cpp
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/Math/LbTwo.cpp") # Source/Math/LbThree.cpp is gone
'''
ONE, TWO, TRUST = f'{RUNTIME_FOLDER}/Vm/LbUnrealOne.cpp', f'{RUNTIME_FOLDER}/Math/LbUnrealTwo.cpp', f'{PREVIEW_FOLDER}/Core/LbUnrealTrust.cpp'


class CoreWrappers(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.put('Core/CMakeLists.txt', CMAKE)
        self.put(f'{CORE}/Live/Preview/LivePreview.cmake', 'set(sources "${CMAKE_CURRENT_LIST_DIR}/LbTrust.cpp")\n')
        for name in ('Vm/LbOne', 'Math/LbTwo', 'PlanRun', 'Interop/LbInteropOne'):
            self.put(f'{CORE}/{name}.cpp', '#include "LbOne.h"\n')
        self.put(f'{CORE}/Live/Preview/LbTrust.cpp', '#if defined(_WIN32)\n#include <windows.h>\n#endif\n')
        tool.write(self.root)

    def put(self, path, text):
        (self.root / path).parent.mkdir(parents=True, exist_ok=True)
        (self.root / path).write_text(text, encoding='utf-8', newline='\n')

    def test_written(self):
        written, by_hand = tool.there(self.root)
        self.assertEqual(sorted(written), sorted([ONE, TWO, TRUST, f'{RUNTIME_FOLDER}/LbUnrealPlanRun.cpp']))
        self.assertEqual(written[ONE], '#include "HAL/Platform.h"\n#include "Vm/LbOne.cpp"\n')
        self.assertEqual(written[TRUST].count('WindowsPlatformTypes.h'), 2)
        self.assertEqual(by_hand, [])
        self.assertEqual(tool.problems(self.root), ([], []))
        self.assertEqual(tool.write(self.root), [])

    def repaired(self, *expected):
        self.assertEqual(tool.problems(self.root), (list(expected), []))
        self.assertTrue(tool.write(self.root))
        self.assertEqual(tool.problems(self.root), ([], []))

    def test_missing(self):
        (self.root / TWO).unlink()
        self.repaired(f'missing: {TWO}')

    def test_different(self):
        self.put(ONE, '#include "Vm/LbOne.cpp"\n')
        self.repaired(f'different: {ONE}')

    def test_left_over(self):
        self.put(f'{RUNTIME_FOLDER}/Live/LbUnrealTrust.cpp', '#include "Live/Preview/LbTrust.cpp"\n')  # a shipping game would get it
        self.repaired(f'left over, no Core source belongs to it: {RUNTIME_FOLDER}/Live/LbUnrealTrust.cpp')

    def test_what_a_person_repairs(self):
        self.put(f'{CORE}/Math/LbThree.cpp', '')
        self.put(f'{RUNTIME_FOLDER}/Module.cpp', '#include "Vm/LbOne.cpp"\nint More;\n')
        tool.write(self.root)
        repaired, by_person = tool.problems(self.root)
        self.assertEqual(repaired, [])
        self.assertEqual([line.split(' ')[0] for line in by_person], [f'{RUNTIME_FOLDER}/Module.cpp', f'{CORE}/Math/LbThree.cpp'])
        self.assertTrue((self.root / RUNTIME_FOLDER / 'Module.cpp').is_file())

    def test_the_way_back(self):
        for source in (f'{CORE}/Vm/LbOne.cpp', f'{CORE}/PlanRun.cpp', f'{CORE}/Math/Random/LbTwo.cpp', f'{CORE}/Live/LbThree.cpp', f'{CORE}/Live/Preview/LbTrust.cpp'):
            self.assertIn(source, sources_of(wrapper_of(source)))
        self.assertEqual(wrapper_of(f'{CORE}/Gpu/LbInteropGpu.cpp'), '')
        self.assertEqual(sources_of(f'{RUNTIME_FOLDER}/LiberaRuntimeCoreModule.cpp'), [])


if __name__ == '__main__':
    unittest.main()
