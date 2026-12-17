#!/usr/bin/env python3
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
import pathlib
import re
import unittest
import xml.etree.ElementTree as ET


class RegisterXML(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        root = pathlib.Path(__file__).resolve().parents[1]
        cls.target = ET.parse(root / "gdb/regstbl.xml").getroot()
        cls.regs = cls.target.findall("./feature/reg")
        cls.by_name = {reg.attrib["name"]: reg.attrib for reg in cls.regs}
        cls.table = (root / "gdb/regstbl.c").read_text()

    def test_target(self):
        self.assertEqual(self.target.tag, "target")
        self.assertEqual(self.target.findtext("architecture"), "riscv:rv32")
        numbers = [int(reg.attrib["regnum"]) for reg in self.regs]
        self.assertEqual(numbers, sorted(set(numbers)))

    def test_widths_and_offsets_match_packets(self):
        rows = re.findall(
            r'\{\s*(\d+),\s*(\d+),\s*RC_\w+,\s*RS_\w+,\s*([^,]+),\s*"([^"]+)"',
            self.table,
        )
        self.assertEqual(len(rows), len(self.regs))
        offset = 0
        for nr, pos, flags, name in rows:
            bits = 64 if "RF_64" in flags else 32
            reg = self.by_name[name]
            self.assertEqual(int(reg["regnum"]), int(nr))
            self.assertEqual(int(reg["bitsize"]), bits)
            self.assertEqual(int(pos), offset)
            offset += bits // 8

    def test_custom_register_numbers(self):
        for name in ("uzero", "ura", "upc", "cycle", "time", "instret"):
            self.assertIn(int(self.by_name[name]["regnum"]), range(3072, 4096))
        self.assertEqual(int(self.by_name["mvendorid"]["regnum"]), 4096 + 0xF11)

    def test_general_register_aliases(self):
        self.assertEqual(self.by_name["zero"]["altname"], "x0")
        self.assertEqual(self.by_name["ut6"]["altname"], "ux31")
        self.assertEqual(self.by_name["a0"]["generic"], "arg1")
        self.assertEqual(self.by_name["pc"]["generic"], "pc")


if __name__ == "__main__":
    unittest.main()
