"""Tests for the read-only client WASM structural inventory."""

import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "client"))
import inventory  # noqa: E402


def uleb(n):
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def vec(items):
    return uleb(len(items)) + b"".join(items)


def section(section_id, payload):
    return bytes([section_id]) + uleb(len(payload)) + payload


def name(text):
    raw = text.encode("utf-8")
    return uleb(len(raw)) + raw


def synthetic_module():
    """(i32, i32) -> i32 add + a caller that calls it with two constants."""
    types = section(1, vec([b"\x60" + vec([b"\x7f", b"\x7f"]) + vec([b"\x7f"])]))
    functions = section(3, vec([uleb(0), uleb(0)]))
    exports = section(7, vec([
        name("add") + b"\x00" + uleb(0),
        name("main") + b"\x00" + uleb(1),
    ]))
    body0 = uleb(0) + b"\x20\x00\x20\x01\x6a\x0b"
    body1 = uleb(0) + b"\x41\x05\x41\x07\x10\x00\x0b"
    code = section(10, vec([
        uleb(len(body0)) + body0,
        uleb(len(body1)) + body1,
    ]))
    return b"\x00asm\x01\x00\x00\x00" + types + functions + exports + code


class SyntheticInventoryTest(unittest.TestCase):
    def test_counts_calls_constants_and_determinism(self):
        with tempfile.TemporaryDirectory() as tmp:
            snapshot = Path(tmp)
            (snapshot / "client.wasm").write_bytes(synthetic_module())
            (snapshot / "client.js").write_bytes(b"")
            first, _, _ = inventory.inventory(snapshot)
            second, _, _ = inventory.inventory(snapshot)
            self.assertEqual(json.dumps(first, sort_keys=True),
                             json.dumps(second, sort_keys=True))
            counts = first["summary.json"]["counts"]
            self.assertEqual(counts["types"], 1)
            self.assertEqual(counts["imports"], 0)
            self.assertEqual(counts["functions"], 2)
            self.assertEqual(counts["exports"], 2)
            functions = first["functions.json"]
            self.assertEqual(functions[1]["calls"],
                             [{"offset": functions[1]["calls"][0]["offset"],
                               "target": 0}])
            self.assertEqual([c["value"] for c in functions[1]["constants"]],
                             [5, 7])
            self.assertEqual(first["summary.json"]["unsupportedCount"], 0)
            self.assertEqual(inventory.check(first), [])

    def test_rejects_non_wasm_input(self):
        with tempfile.TemporaryDirectory() as tmp:
            snapshot = Path(tmp)
            (snapshot / "client.wasm").write_bytes(b"not a wasm file")
            with self.assertRaises(inventory.ParseError):
                inventory.inventory(snapshot)


class FrozenSnapshotInventoryTest(unittest.TestCase):
    SNAPSHOT = ROOT / "reference" / "52618cae"

    def setUp(self):
        if not (self.SNAPSHOT / "client.wasm").exists():
            self.skipTest("frozen client snapshot is not available")

    def test_frozen_client_counts(self):
        output, _, _ = inventory.inventory(self.SNAPSHOT)
        summary = output["summary.json"]
        self.assertEqual(summary["wasm"]["size"], 10085026)
        self.assertEqual(summary["wasm"]["sha256"],
                         "049ab99c570f9209b7b4ebfdd3f772c05751bebf1ab0fb78618e40c376262f42")
        counts = summary["counts"]
        self.assertEqual(counts["types"], 182)
        self.assertEqual(counts["imports"], 362)
        self.assertEqual(counts["functions"], 7572)
        self.assertEqual(counts["exports"], 49)
        self.assertEqual(counts["tableSlots"], 18301)
        self.assertEqual(counts["dataSegments"], 5669)
        self.assertEqual(summary["totals"]["callIndirectSites"], 8269)
        self.assertEqual(summary["unsupportedCount"], 0)
        self.assertEqual(inventory.check(output), [])


if __name__ == "__main__":
    unittest.main()
