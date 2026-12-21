"""Tests Tools/Convert-GpuOperatorNames.py on temporary copies (#294)."""
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
TOOL = ROOT / "Tools/Convert-GpuOperatorNames.py"
NAME = "libera.nodes.gpu/"


def run(*arguments):
    return subprocess.run([sys.executable, str(TOOL), *map(str, arguments)], capture_output=True, text=True, encoding="utf-8")


def program(op):
    return ('{\r\n  "op": "Add", "text": "\\"op\\": \\"Add\\" \u7d75",\r\n  "kernels": [ { "op": "Mul", "nodes": [\r\n'
            '    { "id": "a", "op" : "%s", "value": [1.50, 2e0] },\r\n    { "id": "b", "op": "Mul" } ] } ]\r\n}\r\n' % op)


class Convert(unittest.TestCase):
    def setUp(self):
        self.folder = pathlib.Path(tempfile.mkdtemp(prefix="gpu-names-"))
        self.addCleanup(shutil.rmtree, self.folder)

    def write(self, name, text, bom=b""):
        path = self.folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(bom + text.encode("utf-8"))
        return path

    def test_only_gpu_op_values_change(self):
        path = self.write("sub/a.lfxproj", program("Add"), b"\xef\xbb\xbf")
        before = path.read_bytes()
        dry = run("--dry-run", self.folder)
        self.assertEqual((dry.returncode, path.read_bytes()), (0, before), dry.stderr)
        self.assertIn("Add -> libera.nodes.gpu/Add (1)", dry.stdout)
        self.assertEqual(run(self.folder).returncode, 0)
        expected = before.replace(b'"op" : "Add"', b'"op" : "libera.nodes.gpu/Add"').replace(
            b'"b", "op": "Mul"', b'"b", "op": "libera.nodes.gpu/Mul"')
        self.assertEqual(path.read_bytes(), expected)
        again = run(self.folder)
        self.assertIn("0 of 1 files changed", again.stdout)
        self.assertEqual(path.read_bytes(), expected)
        self.assertEqual([item.name for item in path.parent.iterdir()], ["a.lfxproj"])

    def test_one_refusal_writes_nothing(self):
        good = self.write("a.lfxproj", program("Add"))
        before = good.read_bytes()
        for bad in (program("Nothing"), program("studio.nodes.fx/Add"), "{ not json", json.dumps({"text": program("Add")})):
            self.write("b.lfxproj", bad)
            result = run(self.folder)
            self.assertEqual(result.returncode, 1)
            self.assertIn("b.lfxproj", result.stderr)
            self.assertEqual(good.read_bytes(), before)

    def test_samples_are_converted(self):
        result = run("--dry-run", ROOT / "Editor/Assets")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("\n0 of ", "\n" + result.stdout)


if __name__ == "__main__":
    unittest.main()
