#!/usr/bin/env python3
"""The test of the part of tests/check-shared.py that finds the structs of
the header. It needs no library and no test file: it reads small
headers. A struct with a body is in Header.structs with its fields, or the
read fails with the text of the struct. No struct stays unseen."""

import importlib.util
import os
import tempfile
import unittest

TESTS = os.path.dirname(os.path.abspath(__file__))

spec = importlib.util.spec_from_file_location(
    "check_shared", os.path.join(TESTS, "check-shared.py"))
check_shared = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check_shared)

# Each header below has this struct before and after the text of the case.
FIRST = "typedef struct tz_a { uint32_t x; uint8_t y[16]; } tz_a;\n"
LAST = "typedef struct tz_z { uint64_t v, w; } tz_z;\n"


class FindStructs(unittest.TestCase):
    def structs(self, text):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "tinyzim.h")
            with open(path, "w", encoding="utf-8") as f:
                f.write(FIRST + text + "\n" + LAST)
            return check_shared.Header(path).structs

    def reads(self, text, more):
        want = {"tz_a": ["x", "y"], "tz_z": ["v", "w"]}
        want.update(more)
        self.assertEqual(self.structs(text), want)

    def fails(self, text, word):
        with self.assertRaises(ValueError) as cm:
            self.structs(text)
        self.assertIn("cannot read this struct", str(cm.exception))
        self.assertIn(word, str(cm.exception))

    def test_tag_and_typedef(self):
        self.reads("typedef struct tz_n { uint32_t a; } tz_name;",
                   {"tz_name": ["a"]})

    def test_no_tag(self):
        self.reads("typedef struct { uint32_t a; } tz_anon;",
                   {"tz_anon": ["a"]})
        self.reads("typedef struct{\n    uint32_t a;\n}\ntz_anon;",
                   {"tz_anon": ["a"]})

    def test_no_typedef(self):
        self.fails("struct tz_plain { uint32_t a; };", "tz_plain")
        self.fails("struct tz_plain\n{\n    uint32_t a;\n};", "tz_plain")

    def test_other_forms(self):
        self.fails("typedef struct tz_p { uint32_t a; } tz_p, *tz_ptr;",
                   "tz_ptr")
        self.fails("struct __attribute__((packed)) tz_pack { uint8_t a; };",
                   "tz_pack")
        self.fails("typedef struct tz_out { struct { int a; } in; } tz_out;",
                   "tz_out")

    def test_no_body(self):
        self.reads("typedef struct tz_open tz_open;\n"
                   "struct tz_fwd;\n"
                   "extern \"C\" {\n"
                   "int tz_f(const struct tz_a *a);\n"
                   "}\n"
                   "/* struct tz_comment { int a; }; */", {})


class EachBrace(unittest.TestCase):
    """The general rule: each "{" of the header belongs to
    extern "C", or to a struct or an enum that the script reads. Each other
    "{" is a failure with the text around it."""

    structs = FindStructs.structs
    reads = FindStructs.reads
    fails = FindStructs.fails

    def test_attribute_before_the_tag(self):
        self.fails("#define TZ_AL(n) __attribute__((aligned(n)))\n"
                   "struct TZ_AL(8) tz_mac { uint32_t a; };", "tz_mac")
        self.fails("struct alignas(8) tz_as { uint32_t a; };", "tz_as")
        self.fails("struct [[deprecated]] tz_br { uint32_t a; };", "tz_br")
        self.fails("struct __declspec(align(8)) tz_ds { uint32_t a; };",
                   "tz_ds")

    def test_union(self):
        self.fails("typedef union tz_u { uint32_t a; } tz_u;", "tz_u")
        self.fails("typedef union { uint32_t a; } tz_un;", "tz_un")
        self.fails("union tz_up { uint32_t a; };", "tz_up")

    def test_enum(self):
        self.reads("typedef enum tz_k { TZ_K0, TZ_K1 = 4 } tz_k;", {})
        self.fails("typedef enum { TZ_XX } tz_e;", "TZ_XX")
        self.fails("enum tz_ep { TZ_XX };", "tz_ep")
        self.fails("enum { TZ_XX };", "TZ_XX")
        # The first enum has no name after its body: it is not read together
        # with the enum after it.
        self.fails("typedef enum tz_e1 { TZ_XX };\n"
                   "typedef enum tz_e2 { TZ_YY } tz_e2;", "tz_e1")

    def test_function_body(self):
        self.fails("static inline int tz_in(int a) { return a; }", "tz_in")
        self.fails("extern \"C\" int tz_ec(int a) { return a; }", "tz_ec")

    def test_first_type_in_extern_c(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "tinyzim.h")
            with open(path, "w", encoding="utf-8") as f:
                f.write("extern \"C\" {\nunion tz_first { int a; };\n}\n")
            with self.assertRaisesRegex(ValueError, "union tz_first"):
                check_shared.Header(path)

    def test_comment_marks(self):
        # A "/*" in a "//" comment or in a string starts no comment, so it
        # does not hide the struct after it.
        self.fails("// see src/*\nstruct tz_h1 { int a; };\n/* end */",
                   "tz_h1")
        self.fails("#define TZ_GLOB \"src/*\"\nstruct tz_h2 { int a; };\n"
                   "/* end */", "tz_h2")
        self.reads("// union tz_c { int a; };\n"
                   "#define TZ_INIT { 0, \\\n    { 0 } }", {})


if __name__ == "__main__":
    unittest.main()
