#!/usr/bin/env python3
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
"""Compile generated defaults and check type-driven sysvar parsing."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
COMMON = ROOT / "common"
SCHEMA = """\
@config pre
one bool true
words str "two words"
number int -0x20
mac mac ab:cd:ef:01:23:45
ip ip 192.0.2.1
@config other
number uint 042
@status
flag bool
"""
C_TEST = r"""
#include <assert.h>
#include <string.h>
#include "sysvars.h"
#define OPS(name) const struct sysvar_ops sysvar_##name##_ops = {0}
OPS(bool); OPS(str); OPS(int); OPS(mac); OPS(ip); OPS(uint);
const char sysvar_nullbuf[SYSVAR_BUFLEN];
int main(void)
{
    const unsigned char mac[] = {0xab, 0xcd, 0xef, 1, 0x23, 0x45};
    const unsigned char ip[] = {192, 0, 2, 1};
    assert(sysvar_defval[config_pre_one].v_bool);
    assert(sysvar_defval[config_pre_number].v_int == -32);
    assert(sysvar_defval[config_other_number].v_uint == 34);
    assert(!strcmp(sysvar_defval[config_pre_words].v_str, "two words"));
    assert(!memcmp(sysvar_defval[config_pre_mac].v_mac, mac, sizeof mac));
    assert(!memcmp(&sysvar_defval[config_pre_ip].v_ip, ip, sizeof ip));
    assert(!sysvar_defval[status_flag].v_bool);
}
"""


def generate(directory, schema):
    source = directory / "sysvars.vars"
    source.write_text(schema)
    return subprocess.run(
        ["perl", str(COMMON / "sysvars.pl"), str(source),
         str(directory / "sysvars_gen.h"), str(directory / "sysvars_gen.c"),
         str(directory / "default.cfg")],
        capture_output=True, text=True,
    )


def main():
    with tempfile.TemporaryDirectory(prefix="max80-sysvars-") as directory:
        build = Path(directory)
        result = generate(build, SCHEMA)
        assert result.returncode == 0, result.stderr
        assert "pre.words=two words\n" in (build / "default.cfg").read_text()
        shutil.copyfile(COMMON / "sysvars.h", build / "sysvars.h")
        (build / "test.c").write_text(C_TEST)
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra",
             "-Werror", str(build / "test.c"), str(build / "sysvars_gen.c"),
             "-o", str(build / "test")], check=True,
        )
        subprocess.run([str(build / "test")], check=True, timeout=10)
        assert generate(build, "@config\nbroken bogus\n").returncode
        assert generate(build, "@config\nbroken\n").returncode
    print("PASS: typed defaults, repeated prefixes, quoted spaces and network bytes")


if __name__ == "__main__":
    main()
