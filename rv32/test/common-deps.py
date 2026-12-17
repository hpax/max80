#!/usr/bin/env python3
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest


class CommonDependencies(unittest.TestCase):
    def setUp(self):
        source = pathlib.Path(__file__).resolve().parents[2]
        temporary = tempfile.TemporaryDirectory(prefix="max80-common-deps-")
        self.addCleanup(temporary.cleanup)
        self.root = pathlib.Path(temporary.name)
        for directory in ("common", "rv32", "esp32", "fpga", "tools"):
            (self.root / directory).mkdir()
        (self.root / "rv32/roms").mkdir()
        for name in (
            "common/Makefile",
            "common/asmhelpers.pl",
            "common/iodevs.conf",
            "common/sysvars.vars",
            "common/sysvars.h",
            "rv32/Makefile",
            "esp32/Makefile",
            "fpga/Makefile",
            "common/iodevs.pl",
            "common/sysvars.pl",
        ):
            shutil.copy2(source / name, self.root / name)
        if (source / "common/rules.mk").exists():
            shutil.copy2(source / "common/rules.mk", self.root / "common/rules.mk")
        options = self.root / "myriscv/tools/riscv-opts.mk"
        options.parent.mkdir(parents=True)
        options.touch()

    def make(self, directory, *arguments):
        environment = os.environ.copy()
        for name in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES"):
            environment.pop(name, None)
        result = subprocess.run(
            ["make", "--no-print-directory", "-j16", "-C", directory, *arguments],
            cwd=self.root,
            env=environment,
            text=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
        )
        self.assertEqual(result.returncode, 0, result.stdout)
        return result.stdout

    def change(self, name, text):
        path = self.root / name
        path.write_text(path.read_text() + text)
        latest = max(p.stat().st_mtime_ns for p in (self.root / "common").iterdir()
                     if p.is_file())
        os.utime(path, ns=(latest + 1, latest + 1))

    def test_header_only_sysvars_consumers(self):
        self.make("common")
        for index, directory in enumerate(("rv32", "esp32", "fpga")):
            with self.subTest(directory=directory):
                variable = f"dependency_probe_{index}"
                self.change("common/sysvars.vars",
                            f"\n@config\n{variable} uint {index}\n")
                output = self.make(directory, "../common/sysvars_gen.h")
                self.assertIn(variable,
                              (self.root / "common/sysvars_gen.h").read_text())
                self.assertIn("sysvars.pl", output)
                self.assertNotIn(
                    "sysvars.pl", self.make(directory, "../common/sysvars_gen.h")
                )

    def test_asmhelper_generator_changes(self):
        self.make("common")
        expected = (self.root / "common/asmhelpers.h").read_bytes()
        for directory in ("rv32", "esp32", "fpga"):
            with self.subTest(directory=directory):
                self.change("common/asmhelpers.pl", "\n# Dependency probe\n")
                output = self.make(directory, "../common/asmhelpers.h")
                self.assertIn("asmhelpers.pl", output)
                self.assertEqual(
                    (self.root / "common/asmhelpers.h").read_bytes(), expected
                )
                self.assertNotIn(
                    "asmhelpers.pl", self.make(directory, "../common/asmhelpers.h")
                )

    def test_cold_archive_includes_generated_source(self):
        self.make(
            "rv32", "max80.a", "CC=cc", "AR=ar", "CFLAGS=-I../common",
            "LIBOBJ=$(COMMONOBJ)",
            "genhdrs=../common/iodevs.h ../common/irqtable.h",
        )
        result = subprocess.run(
            ["ar", "t", "rv32/max80.a"], cwd=self.root,
            text=True, capture_output=True, check=True,
        )
        self.assertEqual(result.stdout.splitlines(), ["sysvars_gen.o"])
        self.make("rv32", "clean", "SUBDIRS=")
        for header in ("sysvars_gen.h", "iodevs.h", "irqtable.h"):
            self.assertTrue((self.root / "common" / header).exists())

    def test_shared_object_tracks_generated_and_ordinary_headers(self):
        self.make("common")
        (self.root / "common/probe.c").write_text(
            '#include "sysvars.h"\nint probe(void) { return SYSVAR_COUNT; }\n'
        )
        arguments = (
            "../common/probe.o", "CC=cc", "CFLAGS=-I../common",
            "genhdrs=../common/iodevs.h ../common/irqtable.h",
        )
        self.make("rv32", *arguments)
        obj = self.root / "common/probe.o"
        stamp = obj.stat().st_mtime_ns
        self.change("common/sysvars.vars", "\n@config\ndependency_probe uint 42\n")
        self.make("rv32", *arguments)
        self.assertGreater(obj.stat().st_mtime_ns, stamp)
        self.assertIn("dependency_probe",
                      (self.root / "common/sysvars_gen.h").read_text())
        stamp = obj.stat().st_mtime_ns
        self.make("rv32", *arguments)
        self.assertEqual(obj.stat().st_mtime_ns, stamp)

        self.change("common/sysvars.h", "\n/* Dependency probe */\n")
        self.make("rv32", *arguments)
        self.assertGreater(obj.stat().st_mtime_ns, stamp)
        (self.root / "common/sysvars_gen.h").unlink()
        obj.unlink()
        self.make("rv32", *arguments)
        self.assertTrue((self.root / "common/sysvars_gen.h").exists())

    def test_paired_outputs_and_iodev_inputs(self):
        for directory in ("rv32", "esp32", "fpga"):
            with self.subTest(directory=directory):
                self.make("common")
                names = ("sysvars_gen.c", "sysvars_gen.h",
                         "iodevs.h", "iodevs.vh", "irqtable.h")
                expected = {
                    name: (self.root / "common" / name).read_bytes()
                    for name in names
                }
                (self.root / "common/sysvars_gen.h").unlink()
                output = self.make(directory, "../common/sysvars_gen.c",
                                   "../common/sysvars_gen.h")
                self.assertEqual(output.count("sysvars.pl"), 1)
                self.change("common/iodevs.conf", "\n# Dependency probe\n")
                output = self.make(directory, "../common/iodevs.h",
                                   "../common/iodevs.vh", "../common/irqtable.h")
                self.assertEqual(output.count("iodevs.pl"), 3)
                output = self.make(directory, "../common/iodevs.h",
                                   "../common/iodevs.vh", "../common/irqtable.h")
                self.assertNotIn("iodevs.pl", output)
                for name, contents in expected.items():
                    self.assertEqual(
                        (self.root / "common" / name).read_bytes(), contents
                    )


if __name__ == "__main__":
    unittest.main()
