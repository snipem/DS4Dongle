#!/usr/bin/env python3
"""Firmware <-> host-tool contract for the config reports (0xF6-0xF9).

The packed Config_body (src/config.h) is described a second and third time in
tools/config_tool.py (FIELDS) and tools/config_web.html (FIELDS). Nothing ties
them together at build time, so a field added to the firmware but not to a tool
silently shifts every later byte -- the tool then writes e.g. enable_wake into
lock_volume. This test parses all three and checks that they agree.

Run directly or via ctest (tests/CMakeLists.txt). No third-party modules.
"""
import importlib.util
import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
CONFIG_H = ROOT / "src" / "config.h"
CMD_CPP = ROOT / "src" / "cmd.cpp"
TOOL_PY = ROOT / "tools" / "config_tool.py"
WEB_HTML = ROOT / "tools" / "config_web.html"

C_SIZES = {"uint8_t": 1, "int8_t": 1, "uint16_t": 2, "int16_t": 2, "uint32_t": 4, "float": 4}


def firmware_fields():
    """[(name, offset, size)] of Config_body, in declaration order."""
    src = CONFIG_H.read_text(encoding="utf-8")
    body = re.search(r"struct\s+__attribute__\(\(packed\)\)\s+Config_body\s*\{(.*?)\};", src, re.S)
    assert body, "Config_body not found in src/config.h"
    fields, off = [], 0
    for ctype, name in re.findall(r"^\s*(\w+)\s+(\w+)\s*;", body.group(1), re.M):
        size = C_SIZES[ctype]
        fields.append((name, off, size))
        off += size
    return fields


def firmware_constant(path, name):
    m = re.search(rf"\b{name}\s*=\s*(\d+)", path.read_text(encoding="utf-8"))
    assert m, f"{name} not found in {path.name}"
    return int(m.group(1))


def load_tool():
    spec = importlib.util.spec_from_file_location("config_tool", TOOL_PY)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)  # hid is imported lazily, so this needs no hidapi
    return mod


def tool_fields(tool):
    """[(name, offset, size, reserved)] from config_tool.FIELDS."""
    import struct
    out, off = [], 0
    for name, kind, _ok, _help in tool.FIELDS:
        size = struct.calcsize("<" + tool.KIND_TO_CODE[kind])
        out.append((name, off, size, kind in tool.RESERVED_KINDS))
        off += size
    return out


def web_fields():
    """[(name, offset, size, reserved, min, max)] from config_web.html FIELDS."""
    html = WEB_HTML.read_text(encoding="utf-8")
    out, off = [], 0
    for entry in re.findall(r"\{name:\s*\"[^\"]+\"[^}]*\}", html):
        name = re.search(r"name:\s*\"([^\"]+)\"", entry).group(1)
        size = int(re.search(r"size:\s*(\d+)", entry).group(1))
        reserved = "res: true" in entry
        mn = re.search(r"min:\s*(\d+)", entry)
        mx = re.search(r"max:\s*(\d+)", entry)
        out.append((name, off, size, reserved, mn and int(mn.group(1)), mx and int(mx.group(1))))
        off += size
    assert out, "FIELDS not found in tools/config_web.html"
    return out


class ConfigLayoutContract(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.fw = firmware_fields()
        cls.fw_by_offset = {off: (name, size) for name, off, size in cls.fw}
        cls.fw_size = sum(size for _n, _o, size in cls.fw)
        cls.tool = load_tool()

    def check_named_fields(self, source, fields):
        """Every non-reserved tool field must be the firmware field at that offset."""
        for name, off, size, reserved, *_ in fields:
            if reserved:
                continue
            self.assertIn(off, self.fw_by_offset,
                          f"{source}: {name} at offset {off} does not start a firmware field")
            fw_name, fw_size = self.fw_by_offset[off]
            self.assertEqual((name, size), (fw_name, fw_size),
                             f"{source}: offset {off} is {fw_name} ({fw_size} B) in src/config.h")

    def test_config_tool_matches_firmware(self):
        fields = tool_fields(self.tool)
        self.assertEqual(self.tool.BODY_SIZE, self.fw_size, "config_tool.py BODY_SIZE != sizeof(Config_body)")
        self.check_named_fields("config_tool.py", fields)

    def test_config_web_matches_firmware(self):
        fields = web_fields()
        self.assertEqual(sum(f[2] for f in fields), self.fw_size, "config_web.html size != sizeof(Config_body)")
        self.check_named_fields("config_web.html", fields)

    def test_every_firmware_setting_is_reachable(self):
        """A firmware field the tools neither name nor reserve would be unreachable."""
        for source, fields in (("config_tool.py", tool_fields(self.tool)), ("config_web.html", web_fields())):
            covered = set()
            for _name, off, size, *_ in fields:
                covered.update(range(off, off + size))
            self.assertEqual(covered, set(range(self.fw_size)), f"{source} leaves bytes uncovered")

    def test_both_tools_validate_the_same_ranges(self):
        validators = {name: ok for name, _kind, ok, _h in self.tool.FIELDS if ok is not None}
        for name, _off, _size, reserved, mn, mx in web_fields():
            if reserved or mn is None or name not in validators:
                continue
            for v in range(256):
                self.assertEqual(validators[name](v), mn <= v <= mx,
                                 f"{name}={v}: config_tool.py and config_web.html disagree")

    def test_config_version_matches(self):
        fw = firmware_constant(CONFIG_H, "CONFIG_VERSION")
        self.assertEqual(self.tool.CONFIG_VERSION, fw, "tools/config_tool.py CONFIG_VERSION")
        web = int(re.search(r"const CONFIG_VERSION\s*=\s*(\d+)", WEB_HTML.read_text(encoding="utf-8")).group(1))
        self.assertEqual(web, fw, "tools/config_web.html CONFIG_VERSION")

    def test_report_length_matches_opinionated_descriptor(self):
        fw = firmware_constant(CMD_CPP, "DECLARED_LEN")
        self.assertEqual(self.tool.SET_DATA_LEN, fw)
        web = int(re.search(r"const SET_DATA_LEN\s*=\s*(\d+)", WEB_HTML.read_text(encoding="utf-8")).group(1))
        self.assertEqual(web, fw)
        self.assertLessEqual(self.fw_size, fw, "Config_body no longer fits the 0xF7 report")


if __name__ == "__main__":
    sys.exit(0 if unittest.main(exit=False, verbosity=2).result.wasSuccessful() else 1)
