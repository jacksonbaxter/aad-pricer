#!/usr/bin/env python3
"""scripts/check_writeup_figures.py on made-up trees in a scratch directory.

    python3 -I tests/data/writeup_figures_test.py <scratch-dir>

Each case writes a small tree (a page, its figures table, its recipes, a results file and a
source page), runs the check on it and expects an exit code and one line of its output. The
scratch directory is emptied. Exit 0 when every case gives its expected exit code and line.
Standard library only.
"""
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
CHECK = os.path.join(HERE, "..", "..", "scripts", "check_writeup_figures.py")

RESULTS = """\
host: made-up
perf_cycles: 3000
@section aad_asian
paths 1
steps 12
peak_rss price 2000000
peak_rss tape 2100000
@section report_speed
column cycles real none
row tape 250.4
row price 170.2
@section benchmark_json
{"context": {"caches": [{"type": "Data", "level": 1, "size": 32768}]},
 "benchmarks": [
  {"run_name": "asian.price", "real_time": 100.0, "time_unit": "ns"},
  {"run_name": "asian.price", "real_time": 110.0, "time_unit": "ns"},
  {"run_name": "asian.price", "real_time": 120.0, "time_unit": "ns"},
  {"run_name": "asian.price", "aggregate_name": "mean", "real_time": 110.0, "time_unit": "ns"}
 ]}
"""
SOURCE = """\
# A made-up registration

Predictions: the step between 20 and 28 cycles.
The other step between 20 and 30 cycles.
"""
PAGE = """\
# A made-up write-up

A pricing takes 110 ns, 9.09 million paths/s, cv 9.09%, in a 32 KiB cache.
The tape's memory is 1.05 times the plain run's; recording costs 80.2 cycles.
The registered range was 20 to 28 cycles; the bumps are 2N + 1.
"""


def figures_row(line, text, kind="literal"):
    quoted = f'"{text}"' if "," in text else text
    return f"WRITEUP.md,{line},{quoted},{kind},,why"


def recipe_row(line, text, kind, recipe, digits=""):
    quoted = f'"{text}"' if "," in text else text
    return f'WRITEUP.md,{line},{quoted},{kind},{digits},"{recipe}"'


R = "results/made-up/run.txt"
RATE = f"rate(field('{R}', 'asian;paths'), mean('{R}', 'asian.price'))"
HOLDING = [
    (3, "9.09", "computed", f"quotient({RATE}, 1e6)", ""),
    (3, "9.09", "computed", f"cv('{R}', 'asian.price')", ""),
    (3, "32", "computed", f"quotient(cache('{R}', 1, 'Data'), 1024)", ""),
    (4, "1.05", "computed", f"quotient(rss('{R}', 'asian;tape'), rss('{R}', 'asian;price'))", ""),
    (
        4,
        "80.2",
        "computed",
        f"difference(cell('{R}', 'speed;tape;cycles'), cell('{R}', 'speed;price;cycles'))",
        "",
    ),
    (5, "20", "found", "find('docs/SOURCE.md', 'the step between {} and 28 cycles')", ""),
    (5, "28", "found", "find('docs/SOURCE.md', 'the step between 20 and {} cycles')", ""),
    (5, "2", "unheld", "mathematics", ""),
    (5, "1", "unheld", "mathematics", ""),
]


def tree(page=PAGE, source=SOURCE, rows=None, recipes=None):
    rows = [(line, text) for line, text, *_ in HOLDING] if rows is None else rows
    recipes = HOLDING if recipes is None else recipes
    figures = ["page,line,text,kind,file,cells", "WRITEUP.md,3,110,time_ms,x,y"]
    figures += [figures_row(line, text) for line, text in rows]
    table = ["page,line,text,class,digits,recipe"]
    table += [recipe_row(*recipe) for recipe in recipes]
    return {
        "WRITEUP.md": page,
        "docs/SOURCE.md": source,
        R: RESULTS,
        "results/writeup-figures.csv": "\n".join(figures) + "\n",
        "scripts/writeup_recipes.csv": "\n".join(table) + "\n",
    }


def with_recipe(index, recipe):
    out = list(HOLDING)
    out[index] = out[index][:3] + (recipe, out[index][4])
    return out


HOLDS = "check_writeup_figures: every computed and found row holds"
CASES = [
    ("every class holding passes", tree(), 0, HOLDS),
    (
        "an unheld row is printed and counted",
        tree(),
        0,
        'check_writeup_figures: unheld WRITEUP.md:5 "2": mathematics',
    ),
    (
        "a figure at significant figures holds",
        tree(
            page=PAGE.replace("9.09 million", "9,091,000"),
            rows=[(3, "9,091,000")] + [(line, text) for line, text, *_ in HOLDING[1:]],
            recipes=[(3, "9,091,000", "computed", RATE, "sig 4")] + HOLDING[1:],
        ),  # fmt: skip
        0,
        HOLDS,
    ),
    (
        "a computed figure that differs from its files fails",
        tree(recipes=with_recipe(3, f"quotient(rss('{R}', 'asian;price'), 2000000)")),
        1,
        'check_writeup_figures: FAILED WRITEUP.md:4 "1.05": the files give 1.00',
    ),
    (
        "a found figure its source no longer holds fails",
        tree(source=SOURCE.replace("between 20 and 28", "between 20 and 29")),
        1,
        "check_writeup_figures: FAILED WRITEUP.md:5 \"20\": the words 'the step between {} and 28"
        " cycles' match 0 lines of docs/SOURCE.md, not one",
    ),
    (
        "words that match two lines fail",
        tree(recipes=with_recipe(5, "find('docs/SOURCE.md', 'between {} and')")),
        1,
        "check_writeup_figures: FAILED WRITEUP.md:5 \"20\": the words 'between {} and' match 2"
        " lines of docs/SOURCE.md, not one",
    ),
    (
        "a literal row without a recipe fails",
        tree(recipes=HOLDING[:-1]),
        1,
        'check_writeup_figures: FAILED WRITEUP.md:5 "1": a literal row without a recipe (1 rows,'
        " 0 recipes)",
    ),
    (
        "a recipe without a literal row fails",
        tree(rows=[(line, text) for line, text, *_ in HOLDING[:-1]]),
        1,
        'check_writeup_figures: FAILED WRITEUP.md:5 "1": a recipe without a literal row (1 recipes,'
        " 0 rows)",
    ),
    (
        "a figure not on its page line fails",
        tree(page=PAGE.replace("recording costs 80.2", "recording costs 80.3")),
        1,
        'check_writeup_figures: FAILED WRITEUP.md:4 "80.2": the figure does not stand on its page'
        " line",
    ),
    (
        "an operation outside the set fails",
        tree(recipes=with_recipe(4, f"power(cell('{R}', 'speed;tape;cycles'), 1)")),
        1,
        "check_writeup_figures: FAILED WRITEUP.md:4 \"80.2\": 'power' is neither a reader nor an"
        " operation",
    ),
]


def run(scratch, files):
    shutil.rmtree(scratch, ignore_errors=True)
    for name, text in files.items():
        path = os.path.join(scratch, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as file:
            file.write(text)
    done = subprocess.run(
        [sys.executable, "-I", CHECK, "--root", scratch], capture_output=True, text=True,
        check=False,
    )  # fmt: skip
    return done.returncode, done.stdout + done.stderr


def main():
    if len(sys.argv) != 2:
        print("usage: writeup_figures_test.py <scratch-dir>", file=sys.stderr)
        return 2
    scratch = os.path.abspath(sys.argv[1])
    failures = 0
    for name, files, code, line in CASES:
        got, output = run(scratch, files)
        ok = got == code and line in output.splitlines()
        print(f"{'ok' if ok else 'FAILED':6} {name}: exit {got}, expected {code}")
        if not ok:
            failures += 1
            for text in output.splitlines():
                print("       " + text)
    print(f"writeup_figures_test: {len(CASES) - failures} of {len(CASES)} passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
