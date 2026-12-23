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
ip6 ip6 2001:db8::1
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
OPS(bool); OPS(str); OPS(int); OPS(mac); OPS(ip); OPS(ip6); OPS(uint);
const char sysvar_nullbuf[SYSVAR_BUFLEN];
int main(void)
{
    (void)*(const volatile uint32_t *)SYSVAR_HASH;
    const unsigned char mac[] = {0xab, 0xcd, 0xef, 1, 0x23, 0x45};
    const unsigned char ip[] = {192, 0, 2, 1};
    const unsigned char ip6[] = {0x20, 1, 0xd, 0xb8, 0, 0, 0, 0,
                                0, 0, 0, 0, 0, 0, 0, 1};
    assert(sysvar_defval[config_pre_one].v_bool);
    assert(sysvar_defval[config_pre_number].v_int == -32);
    assert(sysvar_defval[config_other_number].v_uint == 34);
    assert(!strcmp(sysvar_defval[config_pre_words].v_str, "two words"));
    assert(!memcmp(sysvar_defval[config_pre_mac].v_mac, mac, sizeof mac));
    assert(!memcmp(&sysvar_defval[config_pre_ip].v_ip, ip, sizeof ip));
    assert(!memcmp(sysvar_defval[config_pre_ip6].v_ip6, ip6, sizeof ip6));
    assert(!sysvar_defval[status_flag].v_bool);
}
"""

RUNTIME_TEST = r"""
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static int fail_alloc;
static void *test_malloc(size_t size)
{
    if (fail_alloc) {
        fail_alloc = 0;
        return NULL;
    }
    return malloc(size);
}
#define malloc test_malloc
#include "sysvars.c"
#undef malloc
int main(void)
{
    sysvar_init();
    assert(!sysvar_isptr(NULL));
    assert(!sysvar_datasize(NULL, (sysvar_t){0}));
    assert(!setvar_fromstr(sysvar_null, "invalid"));
    assert(!getvar_tostr(sysvar_null));
    assert(!strcmp(getvar_tostr(config_pre_ip), "192.0.2.1"));
    assert(setvar_fromstr(config_pre_ip, "198.51.100.2"));
    assert(!strcmp(getvar_tostr(config_pre_ip), "198.51.100.2"));
    assert(!setvar_fromstr(config_pre_ip, "198.51.100.256"));
    assert(!strcmp(getvar_tostr(config_pre_ip6), "2001:db8::1"));
    assert(setvar_fromstr(config_pre_ip6, "2001:db8::2"));
    assert(!strcmp(getvar_tostr(config_pre_ip6), "2001:db8::2"));
    assert(!setvar_fromstr(config_pre_ip6, "2001::db8::bad"));
    assert(setvar_fromstr(config_pre_mac, "12:34:56:78:9a:bc"));
    assert(!strcmp(getvar_tostr(config_pre_mac), "12:34:56:78:9a:bc"));
    assert(!setvar_fromstr(config_pre_mac, "12:34:56:78:9a:100"));
    assert(setvar_str(config_pre_words, NULL));
    assert(!sysvar_datasize(sysvar_types[config_pre_words],
                           sysvar_val[config_pre_words]));
    assert(setvar_fromstr(config_pre_words, "retained"));
    const char *before = getvar_str(config_pre_words);
    fail_alloc = 1;
    assert(!setvar_fromstr(config_pre_words, "not allocated"));
    assert(getvar_str(config_pre_words) == before);
    assert(!strcmp(before, "retained"));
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
        command = [
            os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra",
            "-Werror", str(build / "test.c"), str(build / "sysvars_gen.c"),
            "-o", str(build / "test")]
        subprocess.run(command, check=True)
        subprocess.run([str(build / "test")], check=True, timeout=10)
        shutil.copyfile(COMMON / "sysvars.c", build / "sysvars.c")
        (build / "common.h").write_text(
            '#define notempty(s) ((s) ? (s) : "")\n')
        (build / "lwip").mkdir()
        (build / "lwip/sockets.h").write_text("#include <arpa/inet.h>\n")
        (build / "runtime.c").write_text(RUNTIME_TEST)
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-O2", "-Wall",
             "-Wextra", "-Werror", "-I" + str(build),
             str(build / "runtime.c"), str(build / "sysvars_gen.c"),
             "-o", str(build / "runtime")], check=True,
        )
        subprocess.run([str(build / "runtime")], check=True, timeout=10)
        header = (build / "sysvars_gen.h").read_text()
        hash_line = next(line for line in header.splitlines()
                         if line.startswith("#define SYSVAR_HASH "))
        assert not generate(build, SCHEMA.replace('"two words"',
                                                 '"new default"')).returncode
        assert hash_line in (build / "sysvars_gen.h").read_text()
        for replacement in ("renamed bool true", "one uint 1"):
            assert not generate(build, SCHEMA.replace("one bool true",
                                                     replacement)).returncode
            assert hash_line not in (build / "sysvars_gen.h").read_text()
        (build / "sysvars_gen.h").write_text(header)
        mismatch = subprocess.run(command, capture_output=True, text=True)
        message = mismatch.stderr.lower()
        assert mismatch.returncode and "sysvar_hash_" in message
        assert "undefined reference" in message or "undefined symbol" in message
        assert generate(build, "@config\nbroken bogus\n").returncode
        assert generate(build, "@config\nbroken\n").returncode
    print("PASS: typed defaults, prefixes, IP/MAC, nulls, allocation failure and schema link guard")


if __name__ == "__main__":
    main()
