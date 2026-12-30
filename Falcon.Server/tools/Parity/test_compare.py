import json
from pathlib import Path
import sys
import tempfile
import unittest

from compare import MARKER, PACK, Trace, compare, prepare, run


class ComparisonTests(unittest.TestCase):
    def test_isolated_pack(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            prepare(root)
            self.assertEqual((root / "behavior_packs/parity/scripts/main.js").read_bytes(),
                             (PACK / "scripts/main.js").read_bytes())
            enabled = json.loads((root / "worlds/Parity/world_behavior_packs.json").read_text())
            self.assertEqual(enabled[0]["pack_id"], json.loads((PACK / "manifest.json").read_text())["header"]["uuid"])

    def test_trace(self):
        trace = Trace()
        self.assertFalse(trace.feed("Loading"))
        self.assertFalse(trace.feed('[warn] ' + MARKER + '{"offset":0,"begin":["x"]}'))
        self.assertFalse(trace.feed(MARKER + '{"name":"x","value":[0,false]}\x1b[0m'))
        self.assertTrue(trace.feed(MARKER + '{"end":1}'))
        self.assertEqual(trace.rows, {"x": {"value": [0, False]}})

    def test_split_manifest(self):
        trace = Trace()
        for i in range(0, 360, 12):
            trace.feed(MARKER + json.dumps({"offset": i, "begin": [f"x{j}" for j in range(i, i + 12)]}))
        self.assertEqual(len(trace.names), 360)
        for offset, name in [(361, "other"), (360, "x0")]:
            with self.assertRaises(ValueError):
                trace.feed(MARKER + json.dumps({"offset": offset, "begin": [name]}))

    def test_invalid_traces(self):
        for records in [
            [{"offset":0,"begin": []}], [{"offset":0,"begin": ["a", "a"]}], [{"end": 0}],
            [{"offset":0,"begin": ["a"]}, {"end": 1}], [{"offset":0,"begin": ["a"]}, {"name": "b", "value": []}],
            [{"offset":0,"begin": ["a"]}, {"name": "a", "value": 1}, {"name": "a", "value": 1}],
            [{"fatal": "bad setup"}], [{"offset":0,"begin": ["a"]}, {"name": "a"}]
        ]:
            with self.subTest(records=records), self.assertRaises(ValueError):
                trace = Trace()
                for record in records:
                    trace.feed(MARKER + json.dumps(record))

    def test_comparison(self):
        for left, right, status in [
            ({"value": {"a": 1, "b": 2}}, {"value": {"b": 2, "a": 1}}, "match"),
            ({"value": [1, 2]}, {"value": [2, 1]}, "difference"),
            ({"value": True}, {"value": 1}, "difference"),
            ({"error": "failed"}, {"error": "failed"}, "error"),
            ({"value": 1}, {"error": "failed"}, "error")
        ]:
            self.assertEqual(compare({"a": left}, {"a": right})["a"]["status"], status)
        with self.assertRaises(ValueError):
            compare({"a": {"value": 2}}, {})

    def test_margins(self):
        def row(value, margin=0.1):
            return {"value": {"approx": {"share": value}, "tolerance": {"share": margin}}}
        for left, right, status in [
            (row(0.5), row(0.58), "match"), (row(0.5), row(0.7), "difference"), (row(None), row(None), "match"),
            (row(None), row(0.0), "difference"), (row(0.5), row(0.5, 1), "difference"), (row(0.5), {"value": 0.5}, "difference")
        ]:
            self.assertEqual(compare({"a": left}, {"a": right})["a"]["status"], status)

    def test_process(self):
        program = """
print('FALCON_PARITY {"offset":0,"begin":["a"]}')
print('FALCON_PARITY {"name":"a","value":42}')
print('FALCON_PARITY {"end":1}')
assert input() == 'stop'
"""
        with tempfile.TemporaryDirectory() as tmp:
            cmd = [sys.executable, "-u", "-c"]
            self.assertEqual(run(cmd + [program], tmp), {"a": {"value": 42}})
            with self.assertRaises(RuntimeError):
                run(cmd + ["pass"], tmp)
            with self.assertRaises(TimeoutError):
                run(cmd + ["input()"], tmp, timeout=0.1)
