#!/usr/bin/env python3
"""scripts/simd_vectorisation_record.py on synthetic sources, records and a stand-in compiler, and
on a fixture compiled by a build's own compiler.

    python3 -I tests/bench/simd_vectorisation_record_test.py <scratch-dir>
    python3 -I tests/bench/simd_vectorisation_record_test.py <scratch-dir> --compile <build dir>

Two shapes of bench source are written, as the file stood at 8bb2116 (the math closure through a
pointer, PhiloxScalar, xoshiro256++) and with Novec<F>, Plain<F> and PhiloxNovec; each record holds
the remarks a compiler writes for those loops (vectorised or not, at what width, a call left out of
line). The stand-in compiler writes an object from the source's bytes and, when asked for the
record, the record kept for that unit. Each refusal is shown on a record or build changed in one
respect.

With --compile, nothing of the stand-in: tests/bench/vectorisation_fixture.cpp is compiled with the
build's own command of src/pricer/pricer.cpp, and the script's --unit mode makes its record with
the real compiler. The record must report the fixture's loop vectorised, with its width, and its
straight-line pair packed; a record narrowed to either vectoriser's pass, or to one by two filters
of which the last overrides the first, or made without the record's arguments, must be refused.
Exit 77 (skipped) when the build's command cannot report both vectorisers at compile time: a
compiler other than Clang, an optimisation level below -O2, LTO (the vectorisers then run at the
link), or either vectoriser switched off.

Exit 0 if all hold.
"""

import contextlib
import hashlib
import importlib.util
import io
import json
import pathlib
import shlex
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts" / "simd_vectorisation_record.py"
FIXTURE = "tests/bench/vectorisation_fixture.cpp"
# The arguments registration 5 names for the second compile, as the script must give them.
RECORD_ARGS = "-Xclang -opt-record-file -Xclang {file} -Xclang -opt-record-format -Xclang yaml"
SKIPPED = 77
COMMIT = "c" * 40
failures = []

OLD = """// bench/simd_bench.cpp as at 8bb2116, its timed scalar loops only
void PhiloxScalar(std::uint64_t seed, std::uint64_t first, std::span<std::uint32_t> out) {
  const int key = 0;
  for (std::size_t b = 0; b < out.size() / 4; ++b) {
  }
}
void Xoshiro() {
  for (std::uint64_t& word : out) word = generator.Next();
}
void Indirect() {
  for (std::size_t i = 0; i < in->size(); ++i) {
  }
}
"""
NEW = OLD + """template <double (*F)(double)>
void Novec(std::span<const double> in, std::span<double> out) {
  const std::size_t n = in.size();
  for (std::size_t i = 0; i < n; ++i) out[i] = F(in[i]);
}
template <double (*F)(double)>
void Plain(std::span<const double> in, std::span<double> out) {
  for (std::size_t i = 0; i < in.size(); ++i) out[i] = F(in[i]);
}
[[gnu::noinline]] void PhiloxNovec(std::uint64_t seed, std::uint64_t first,
                                   std::span<std::uint32_t> out) {
  for (std::size_t b = 0; b < blocks; ++b) {
  }
}
"""
PHILOX, XOSHIRO, INDIRECT, NOVEC, PLAIN, PHILOX_NOVEC = 4, 8, 11, 17, 21, 25
KERNELS = ("InlineExp", "InlineLog", "InlineInverseNormal", "InlineNormalCdf")
PHILOX_CLOSURE = "_ZNSt3__110__function6__funcIZN12_GLOBAL__N_19AddPhiloxERKNS2_8WorkloadE3$_0FvmEEclEOm"
XOSHIRO_CLOSURE = "_ZNSt3__110__function6__funcIZN12_GLOBAL__N_110AddXoshiroERKNS2_8WorkloadE3$_0FvmEEclEOm"
MATH_CLOSURE = "_ZNSt3__110__function6__funcIZN12_GLOBAL__N_111PrepareMathERKNS2_7OptionsE3$_2FvyEEclEOy"


def mangled(form, kernel):
    return f"_ZN12_GLOBAL__N_15{form}IXadL_ZNS_{len(kernel)}{kernel}EdEEEEvNSt3__14spanIKdLm1EEENS2_IdLm1EEE"


def remark(kind, pass_, name, function, line, args=(), file="bench/simd_bench.cpp", wrap=False):
    loc = f"{{ File: '{file}', Line: {line}, Column: 3 }}"
    if wrap:
        loc = f"{{ File: '{file}', \n                   Line: {line}, Column: 3 }}"
    lines = [f"--- !{kind}", f"Pass:            {pass_}", f"Name:            {name}", f"DebugLoc:        {loc}",
             f"Function:        '{function}'", "Args:"]  # fmt: skip
    lines += [f"  - {k}: '{v}'" for k, v in args] or ["  - String:          'x'"]
    return "\n".join(lines) + "\n...\n"


def vectorised(function, line, width="4", file="bench/simd_bench.cpp"):
    return remark("Passed", "loop-vectorize", "Vectorized", function, line,
                  [("VectorizationFactor", width), ("InterleaveCount", "1")], file)  # fmt: skip


def missed(function, line):
    return remark("Missed", "loop-vectorize", "MissedDetails", function, line)


def bench_record(new=True, novec_vectorised=False, drop=None, slp=True):
    out = [missed(MATH_CLOSURE, INDIRECT), missed(XOSHIRO_CLOSURE, XOSHIRO), vectorised(PHILOX_CLOSURE, PHILOX),
           missed("_ZN12_GLOBAL__N_111PrepareMathERKNS_7OptionsE", PHILOX)]  # fmt: skip
    if not new:
        return "".join(out)
    for kernel in KERNELS:
        nv, pl = mangled("Novec", kernel), mangled("Plain", kernel)
        if novec_vectorised and kernel == "InlineExp":
            out.append(vectorised(nv, NOVEC))
        elif drop != kernel:
            out.append(remark("Analysis", "loop-vectorize", "AllDisabled", nv, NOVEC, wrap=True))
        out.append(vectorised(pl, PLAIN) if kernel in ("InlineExp", "InlineLog") else missed(pl, PLAIN))
    for form in ("Novec", "Plain"):
        out.append(remark("Missed", "inline", "TooCostly", mangled(form, "InlineNormalCdf"), 30,
                          [("Callee", "_ZN4aadp6pricer9NormalCdfEd"), ("Caller", mangled(form, "InlineNormalCdf"))]))
    out.append(remark("Analysis", "loop-vectorize", "AllDisabled", "_ZN12_GLOBAL__N_111PhiloxNovecEmmNSt3__14spanIjLm1EEE",
                      PHILOX_NOVEC))  # fmt: skip
    # The straight-line vectoriser: in the out-of-line normal CDF, and in exp's plain loop.
    if slp:
        out.append(straight_line("_ZN4aadp6pricer9NormalCdfEd", 99, "src/math/exp.hpp"))
        out.append(straight_line(mangled("Plain", "InlineExp"), PLAIN))
    return "".join(out)


def straight_line(function, line, file="bench/simd_bench.cpp"):
    return remark("Passed", "slp-vectorizer", "VectorizedList", function, line, [("Cost", "-4"), ("TreeSize", "6")], file)


def pricer_record(loops=True):
    if not loops:  # both vectorisers looked and did nothing
        return missed("_ZN4aadp6pricer5PriceEv", 40) + remark(
            "Missed", "slp-vectorizer", "NotBeneficial", "_ZN4aadp6pricer5PriceEv", 41, file="src/pricer/pricer.cpp")
    return (vectorised("_ZN4aadp6pricer6detail10AccumulateEv", 77, "2", "src/pricer/estimate.hpp")
            + missed("_ZN4aadp6pricer5PriceEv", 40)
            + straight_line("_ZN4aadp6pricer9NormalCdfEd", 76, "src/pricer/normal_cdf.hpp"))  # fmt: skip


# The stand-in compiler: the object is a digest of the source; with the record arguments it also
# copies the record kept beside it for that unit (<stem>.yaml); if changes-object.txt is there,
# the record arguments change the object, as the driver's flag does on one host.
COMPILER = '''import hashlib, pathlib, shutil, sys
args = sys.argv[1:]
here = pathlib.Path(__file__).parent
out = pathlib.Path(args[args.index("-o") + 1])
src = pathlib.Path(args[args.index("-c") + 1])
body = b"object " + hashlib.sha256(src.read_bytes()).hexdigest().encode()
if "-opt-record-file" in args:
    shutil.copy(here / (src.stem + ".yaml"), args[args.index("-opt-record-file") + 2])
    if (here / "changes-object.txt").exists():
        body += b" with debug sections"
out.write_bytes(body)
'''


def check(what, ok):
    print(("ok: " if ok else "FAILED: ") + what)
    if not ok:
        failures.append(what)


def tree(scratch, name, source, bench_yaml, pricer_yaml, flags=("-O3",)):
    """A root with the two units, and a build with their commands, objects and the binary."""
    root = scratch / name
    shutil.rmtree(root, ignore_errors=True)
    build = root / "build" / "release"
    entries = []
    for rel, obj, text, yaml_text in (
        ("bench/simd_bench.cpp", "CMakeFiles/aadp_bench_simd.dir/bench/simd_bench.cpp.o", source, bench_yaml),
        ("src/pricer/pricer.cpp", "CMakeFiles/aadp_pricer.dir/src/pricer/pricer.cpp.o", "// the pricer\n", pricer_yaml),
    ):  # fmt: skip
        path = root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        (root / (path.stem + ".yaml")).write_text(yaml_text, encoding="utf-8")
        (build / obj).parent.mkdir(parents=True, exist_ok=True)
        command = [sys.executable, "-I", str(root / "cc.py"), *flags, "-o", obj, "-c", str(path)]
        entries.append({"directory": str(build), "arguments": command, "file": str(path), "output": obj})
    (root / "cc.py").write_text(COMPILER, encoding="utf-8")
    (build / "compile_commands.json").write_text(json.dumps(entries), encoding="utf-8")
    for e in entries:
        subprocess.run(e["arguments"], cwd=build, check=True)
    binary = build / "bin" / "aadp_bench_simd"
    binary.parent.mkdir()
    binary.write_bytes(b"a bench binary")
    return root, build, hashlib.sha256(binary.read_bytes()).hexdigest()


def run(*args):
    done = subprocess.run([sys.executable, "-I", str(SCRIPT), *args], capture_output=True, text=True, check=False)
    return done.returncode, done.stdout, done.stderr


def rows_of(text, section="simd_vectorisation"):
    body = text.split(f"@section report_{section}\n", 1)[-1].split("@section", 1)[0]
    return {line.split()[1]: line.split()[2:] for line in body.splitlines() if line.startswith("row ")}


def read(root):
    return run("--read", str(root / "simd_bench.yaml"), "--source", str(root / "bench" / "simd_bench.cpp"))


def read_cases(scratch):
    root, _, _ = tree(scratch, "read-old", OLD, bench_record(new=False), pricer_record())
    rc, out, err = read(root)
    rows = rows_of(out)
    check("the file as at 8bb2116 is read", rc == 0 and sorted(rows) == sorted(
        ["exp-scalar", "log-scalar", "inverse-normal-scalar", "normal-cdf-scalar", "philox-scalar", "xoshiro256pp-scalar"]))
    check("its math loop is one call through a pointer", rows.get("exp-scalar") == ["no", "1", "none", "through_a_pointer"])
    check("its Philox loop is read in the timed closure alone", rows.get("philox-scalar") == ["yes", "4", "yes", "none"])
    check("the xoshiro256++ loop is read", rows.get("xoshiro256pp-scalar") == ["no", "1", "yes", "none"])

    root, _, _ = tree(scratch, "read-new", NEW, bench_record(), pricer_record())
    rc, out, err = read(root)
    rows = rows_of(out)
    check("the corrected file is read", rc == 0 and len(rows) == 15)
    check("exp-plain reads as vectorised 4 wide", rows.get("exp-plain") == ["yes", "4", "yes", "none"])
    check("exp-novec reads as not vectorised", rows.get("exp-novec") == ["no", "1", "yes", "none"])
    check("the normal CDF's novec loop names its out-of-line call",
          rows.get("normal-cdf-novec") == ["no", "1", "no", "aadp::pricer::NormalCdf"])  # fmt: skip
    check("philox-novec and philox-plain are read",
          rows.get("philox-novec") == ["no", "1", "yes", "none"] and rows.get("philox-plain") == ["yes", "4", "yes", "none"])
    slp = rows_of(out, "simd_slp")
    check("the normal CDF's out-of-line call's straight-line sites are listed",
          slp.get("normal-cdf-novec.1") == ["aadp::pricer::NormalCdf", "exp.hpp:99"]
          and slp.get("normal-cdf-plain.1") == ["aadp::pricer::NormalCdf", "exp.hpp:99"])  # fmt: skip
    check("a loop's own function's straight-line site is listed with its line",
          slp.get("exp-plain.1", [None, None])[1] == f"simd_bench.cpp:{PLAIN}" and "exp-plain.2" not in slp)
    check("a loop with no straight-line site has the one row none",
          slp.get("exp-novec.0") == ["none", "none"] and slp.get("xoshiro256pp-scalar.0") == ["none", "none"])

    root, _, _ = tree(scratch, "read-novec", NEW, bench_record(novec_vectorised=True), pricer_record())
    rc, out, err = read(root)
    check("a record with a vectorised novec loop is refused",
          rc == 2 and "exp-novec: the record shows the loop vectorised" in err)  # fmt: skip

    root, _, _ = tree(scratch, "read-missing", NEW, bench_record(drop="InlineLog"), pricer_record())
    rc, out, err = read(root)
    check("a loop with no remark is refused", rc == 2 and "log-novec: the record has no loop-vectorize remark" in err)

    root, _, _ = tree(scratch, "read-source", NEW.replace("i < n; ++i", "i + 1 < n; ++i"), bench_record(), pricer_record())
    rc, out, err = read(root)
    check("a source without the novec loop's text is refused", rc == 2 and "the novec loop" in err)


def make(root, build, sha, out, *extra):
    return run("--build", str(build), "--root", str(root), "--binary-sha256", sha, "--commit", COMMIT,
               "--host", "host-a", "--out", str(out), *extra)  # fmt: skip


def make_cases(scratch):
    root, build, sha = tree(scratch, "make", NEW, bench_record(), pricer_record())
    out = scratch / "make-out" / "simd-vectorisation-20261201T000000Z.txt"
    out.parent.mkdir(exist_ok=True)
    rc, so, err = make(root, build, sha, out)
    check("a build whose second compiles give its objects is recorded", rc == 0 and out.is_file())
    text = out.read_text(encoding="utf-8") if out.is_file() else ""
    obj = build / "CMakeFiles" / "aadp_bench_simd.dir" / "bench" / "simd_bench.cpp.o"
    check("the record names the commit, the host and the binary's sha256",
          f"commit: {COMMIT}" in text and "host_label: host-a" in text and f"binary_sha256: {sha}" in text)
    check("the record names the object's sha256", f"object_sha256: {hashlib.sha256(obj.read_bytes()).hexdigest()}" in text)
    check("the bench table is written", rows_of(text).get("normal-cdf-plain") == ["no", "1", "no", "aadp::pricer::NormalCdf"])
    check("the pricer's vectorised loop is listed",
          rows_of(text, "pricer_vectorised_loops").get("loop-1") == ["aadp::pricer::detail::Accumulate", "estimate.hpp:77", "2"])
    check("the pricer's straight-line sites are listed",
          rows_of(text, "pricer_slp") == {"site.1": ["aadp::pricer::NormalCdf", "normal_cdf.hpp:76"]})
    check("the bench's straight-line table is written", rows_of(text, "simd_slp").get("log-novec.0") == ["none", "none"])
    check("the work folder is removed", not (out.parent / (out.name + ".work")).exists())

    root2, build2, sha2 = tree(scratch, "make-none", NEW, bench_record(), pricer_record(loops=False))
    out2 = scratch / "make-out" / "none.txt"
    rc, so, err = make(root2, build2, sha2, out2)
    text = out2.read_text(encoding="utf-8") if out2.is_file() else ""
    check("a pricer with no vectorised loop has the one row none",
          rc == 0 and rows_of(text, "pricer_vectorised_loops") == {"none": ["none", "none", "0"]}
          and rows_of(text, "pricer_slp") == {"site.0": ["none", "none"]})  # fmt: skip

    rc, so, err = run("--build", str(build2), "--root", str(root2), "--binary-sha256", sha2, "--commit", COMMIT,
                      "--host", "host-b")  # fmt: skip
    made = list((root2 / "results" / "host-b" / "records").glob("simd-vectorisation-*.txt"))
    check("by default the record goes to results/<host>/records/", rc == 0 and len(made) == 1)

    out.unlink(missing_ok=True)
    rc, so, err = make(root, build, "0" * 64, out)
    check("a binary whose sha256 is not the measured one is refused",
          rc == 2 and "its sha256 is not the measured binary's" in err and not out.exists())  # fmt: skip

    (root / "changes-object.txt").write_text("yes", encoding="utf-8")
    rc, so, err = make(root, build, sha, out)
    check("a second compile whose object differs is refused",
          rc == 2 and "simd_bench.cpp.o byte for byte; no record is made" in err and not out.exists())  # fmt: skip
    (root / "changes-object.txt").unlink()

    pricer_obj = build / "CMakeFiles" / "aadp_pricer.dir" / "src" / "pricer" / "pricer.cpp.o"
    kept = pricer_obj.read_bytes()
    pricer_obj.write_bytes(b"another object")
    rc, so, err = make(root, build, sha, out)
    check("a pricer object the second compile does not give is refused",
          rc == 2 and "pricer.cpp.o byte for byte" in err and not out.exists())  # fmt: skip
    pricer_obj.write_bytes(kept)

    unit = ["--unit", "src/pricer/pricer.cpp", "--unit-object", "CMakeFiles/aadp_pricer.dir/src/pricer/pricer.cpp.o"]
    out_unit = scratch / "make-out" / "unit.txt"
    rc, so, err = run(*unit, "--build", str(build), "--root", str(root), "--commit", COMMIT, "--host", "host-a",
                      "--binary", "bin/aadp_bench_simd", "--binary-sha256", sha, "--out", str(out_unit))  # fmt: skip
    text = out_unit.read_text(encoding="utf-8") if out_unit.is_file() else ""
    check("a unit of any build is recorded alone",
          rc == 0 and rows_of(text, "unit_vectorised_loops").get("loop-1")
          == ["aadp::pricer::detail::Accumulate", "estimate.hpp:77", "2"] and "unit: src/pricer/pricer.cpp" in text)
    check("a unit's straight-line sites are listed",
          rows_of(text, "unit_slp") == {"site.1": ["aadp::pricer::NormalCdf", "normal_cdf.hpp:76"]})
    out_unit.unlink(missing_ok=True)
    for name, outside in (("--unit-object", str(build / "CMakeFiles" / "aadp_pricer.dir" / "src" / "pricer" / "pricer.cpp.o")),
                          ("--unit", "../" + root.name + "/src/pricer/pricer.cpp")):  # fmt: skip
        args = dict(zip(unit[::2], unit[1::2]))
        args[name] = outside
        rc, so, err = run(*[x for kv in args.items() for x in kv], "--build", str(build), "--root", str(root),
                          "--commit", COMMIT, "--host", "host-a", "--out", str(out_unit))  # fmt: skip
        check(f"a unit named by a path outside the tree ({name}) is refused",
              rc == 2 and "not a path inside the root or the build" in err and not out_unit.exists())
    rc, so, err = run(*unit, "--build", str(build), "--root", str(root), "--commit", COMMIT, "--host", "host-a",
                      "--binary", "bin/aadp_bench_simd", "--binary-sha256", "0" * 64, "--out", str(out_unit))  # fmt: skip
    check("a unit whose binary is not the measured one is refused", rc == 2 and not out_unit.exists())
    pricer_obj.write_bytes(b"another object")
    rc, so, err = run(*unit, "--build", str(build), "--root", str(root), "--commit", COMMIT, "--host", "host-a",
                      "--out", str(out_unit))  # fmt: skip
    check("a unit whose object the second compile does not give is refused", rc == 2 and not out_unit.exists())
    pricer_obj.write_bytes(kept)

    root3, build3, sha3 = tree(scratch, "make-novec", NEW, bench_record(novec_vectorised=True), pricer_record())
    rc, so, err = make(root3, build3, sha3, out)
    check("a build whose record shows a vectorised novec loop is refused", rc == 2 and not out.exists())

    silence_cases(scratch, out)


def silence_cases(scratch, out):
    """A record silent on one vectoriser's pass is refused: its `no` and `none` would be absences
    of remarks. The straight-line pass may be silent only where the build's command switches it off."""
    root, build, sha = tree(scratch, "silent-slp", NEW, bench_record(slp=False), pricer_record())
    rc, so, err = make(root, build, sha, out)
    check("a record with no remark of the straight-line vectoriser's pass is refused",
          rc == 2 and "simd_bench.cpp: the record holds no remark of the slp-vectorizer pass" in err
          and not out.exists())  # fmt: skip
    pricer_slp_only = remark("Missed", "slp-vectorizer", "NotBeneficial", "_ZN4aadp6pricer5PriceEv", 41,
                             file="src/pricer/pricer.cpp")  # fmt: skip
    root, build, sha = tree(scratch, "silent-loop", NEW, bench_record(), pricer_slp_only)
    rc, so, err = make(root, build, sha, out)
    check("a record with no remark of the loop vectoriser's pass is refused",
          rc == 2 and "pricer.cpp: the record holds no remark of the loop-vectorize pass" in err
          and not out.exists())  # fmt: skip
    loops_only = missed("_ZN4aadp6pricer5PriceEv", 40)
    unit = ["--unit", "src/pricer/pricer.cpp", "--unit-object", "CMakeFiles/aadp_pricer.dir/src/pricer/pricer.cpp.o",
            "--commit", COMMIT, "--host", "host-a"]  # fmt: skip
    out_unit = scratch / "make-out" / "unit-silent.txt"
    for name, flags, ok in (("-fno-slp-vectorize", ("-O3", "-fno-vectorize", "-fno-slp-vectorize"), True),
                            ("-fno-slp-vectorize then -fslp-vectorize", ("-O3", "-fno-slp-vectorize", "-fslp-vectorize"), False),
                            ("-fno-vectorize alone", ("-O3", "-fno-vectorize"), False)):  # fmt: skip
        root, build, _ = tree(scratch, "silent-off", NEW, bench_record(), loops_only, flags)
        out_unit.unlink(missing_ok=True)
        rc, so, err = run(*unit, "--build", str(build), "--root", str(root), "--out", str(out_unit))
        if ok:
            check(f"a unit whose build has {name} is recorded with no straight-line remark",
                  rc == 0 and rows_of(out_unit.read_text(encoding="utf-8"), "unit_slp") == {"site.0": ["none", "none"]})
        else:
            check(f"a unit whose build has {name} and no straight-line remark is refused",
                  rc == 2 and "no remark of the slp-vectorizer pass" in err and not out_unit.exists())  # fmt: skip


def build_command(build):
    """The build's own command for src/pricer/pricer.cpp, as argv, without its output, its source
    and any dependency-file options; None if the build has no such command."""
    pricer = (ROOT / "src" / "pricer" / "pricer.cpp").resolve()
    entries = json.loads((build / "compile_commands.json").read_text(encoding="utf-8"))
    match = [e for e in entries if pathlib.Path(e["directory"], e["file"]).resolve() == pricer]
    if len(match) != 1:
        return None
    argv = match[0].get("arguments") or shlex.split(match[0]["command"])
    kept, skip = [], False
    for a in argv:
        if skip:
            skip = False
        elif a in ("-o", "-MF", "-MT", "-MQ"):
            skip = True
        elif a not in ("-c", "-MD", "-MMD") and pathlib.Path(match[0]["directory"], a).resolve() != pricer:
            kept.append(a)
    return kept


def cannot_report(argv):
    """Why a compile with this command cannot report both vectorisers at compile time, or None."""
    version = subprocess.run([argv[0], "--version"], capture_output=True, text=True, check=False).stdout
    levels = [a for a in argv if a.startswith("-O")]
    last = {flag: [a for a in argv if a in (f"-f{flag}", f"-fno-{flag}")][-1:] for flag in ("vectorize", "slp-vectorize")}
    if "clang version" not in version:
        return f"the build's compiler is not Clang ({version.splitlines()[0] if version else argv[0]})"
    if not levels or levels[-1] not in ("-O2", "-O3", "-Ofast"):
        return f"the build optimises at {levels[-1] if levels else '-O0'}, below -O2"
    if any(a.startswith("-flto") for a in argv):
        return "the build uses LTO, so the vectorisers run at the link"
    if any(v == [f"-fno-{flag}"] for flag, v in last.items()):
        return "the build switches a vectoriser off"
    return None


def script_module():
    sys.dont_write_bytecode = True  # importing leaves no scripts/__pycache__ in the tracked tree
    spec = importlib.util.spec_from_file_location("simd_vectorisation_record", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def compile_cases(scratch, build):
    """The fixture through the script's own compile, with the build's compiler and command."""
    flags = build_command(build)
    if flags is None:
        check(f"{build}/compile_commands.json has one command for src/pricer/pricer.cpp", False)
        return
    reason = cannot_report(flags)
    if reason:
        print(f"skipped: {reason}")
        return SKIPPED
    work = scratch / "compile"
    fixture_build = work / "build"
    fixture_build.mkdir(parents=True)
    source = (ROOT / FIXTURE).resolve()
    command = [*flags, "-o", "fixture.o", "-c", str(source)]
    entry = {"directory": str(fixture_build), "arguments": command, "file": str(source), "output": "fixture.o"}
    (fixture_build / "compile_commands.json").write_text(json.dumps([entry]), encoding="utf-8")
    done = subprocess.run(command, cwd=fixture_build, capture_output=True, text=True, check=False)
    check("the fixture compiles with the build's own command", done.returncode == 0)
    if done.returncode != 0:
        print(done.stderr[-2000:])
        return
    lines = [line.strip() for line in source.read_text(encoding="utf-8").splitlines()]
    loop_at = [f"vectorisation_fixture.cpp:{i + 1}" for i, line in enumerate(lines) if line.startswith("for (")]
    pair_at = {f"vectorisation_fixture.cpp:{i + 1}" for i, line in enumerate(lines) if line.startswith("out[")}
    unit = ["--unit", FIXTURE, "--unit-object", "fixture.o", "--build", str(fixture_build), "--root", str(ROOT),
            "--commit", COMMIT, "--host", "host-a"]  # fmt: skip

    out = work / "fixture.txt"
    rc, so, err = run(*unit, "--out", str(out))
    text = out.read_text(encoding="utf-8") if out.is_file() else ""
    if rc != 0:
        print(err.strip())
    loops = list(rows_of(text, "unit_vectorised_loops").values())
    print(f"the fixture's record: loops {loops}; straight-line sites {list(rows_of(text, 'unit_slp').values())}")
    check("the fixture's loop is reported vectorised, with its width",
          rc == 0 and len(loop_at) == 1 and any(f == "fixture::Loop" and w == loop_at[0] and int(vf) >= 2
                                                 for f, w, vf in loops))  # fmt: skip
    check("the fixture's straight-line pair is reported packed",
          rc == 0 and any(f == "fixture::Pair" and w in pair_at for f, w in rows_of(text, "unit_slp").values()))

    # The same compile with the record's arguments narrowed, dropped, or filtered twice: each
    # record is refused by the script itself, not read as one with nothing vectorised.
    module = script_module()
    narrowed = "-Xclang -opt-record-passes -Xclang {}"
    for name, args, words in (
        ("narrowed to the loop vectoriser's pass", f"{RECORD_ARGS} {narrowed.format('loop-vectorize')}",
         "no remark of the slp-vectorizer pass"),
        ("narrowed to the straight-line vectoriser's pass", f"{RECORD_ARGS} {narrowed.format('slp-vectorizer')}",
         "no remark of the loop-vectorize pass"),
        ("filtered twice, the second filter overriding the first",
         f"{RECORD_ARGS} {narrowed.format('loop-vectorize')} {narrowed.format('slp-vectorizer')}",
         "no remark of the loop-vectorize pass"),
        ("made without the record's arguments", "", "the second compile failed"),
    ):  # fmt: skip
        module.RECORD_ARGS = args
        out_narrow = work / "narrowed.txt"
        out_narrow.unlink(missing_ok=True)
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr), contextlib.redirect_stdout(io.StringIO()):
            rc = module.main([*unit, "--out", str(out_narrow)])
        check(f"a record {name} is refused", rc == 2 and words in stderr.getvalue() and not out_narrow.exists())
    return None


def main():
    if len(sys.argv) not in (2, 4) or (len(sys.argv) == 4 and sys.argv[2] != "--compile"):
        print(__doc__, file=sys.stderr)
        return 2
    scratch = pathlib.Path(sys.argv[1]).resolve()
    shutil.rmtree(scratch, ignore_errors=True)
    scratch.mkdir(parents=True)
    if len(sys.argv) == 4:
        if compile_cases(scratch, pathlib.Path(sys.argv[3]).resolve()) == SKIPPED:
            return SKIPPED
    else:
        read_cases(scratch)
        make_cases(scratch)
    if failures:
        print(f"simd_vectorisation_record_test: {len(failures)} FAILED")
        return 1
    print("simd_vectorisation_record_test: all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
