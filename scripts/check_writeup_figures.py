#!/usr/bin/env python3
"""Holds the write-up's literal figures against the committed files their recipes name.

    python3 -I scripts/check_writeup_figures.py [--root <dir>]

results/writeup-figures.csv gives a row for each number of the write-up's hand-written lines
(WRITEUP.md, README.md, results/missed-why.csv, results/missed-groups.csv). The docs tool
(aadp_results_table --docs) reads the rows of a computed kind against their files. This script
reads the rows of kind "literal", and scripts/writeup_recipes.csv, which gives each of them a
recipe, keyed by page, line and the figure's text. A recipe is of one of three classes:

  computed  The recipe is arithmetic on committed files: an expression of the readers and the
            operations below. The value is written as the figure is written (its decimals, its
            thousands commas, or "sig N" significant figures when the digits column says so;
            without its sign, which is in the words) and must equal the text.
  found     find(FILE, 'WORDS'): WORDS, with {} standing for the figure as written, must match
            exactly one line of FILE. That line holds the figure: a registration's text, a quoted
            source in BENCHMARKS.md, a constant of src/.
  unheld    Nothing in the tree can hold the figure. The recipe is the word that says why (a
            name, mathematics, a type's size, a number the source writes in words, a record not
            in the tree); the script prints each such row and counts them.

Every literal row needs a recipe and every recipe a literal row (the same number of each for a
page, line and text); each row's figure must stand on its page line. The exit code is 0 only if
all of that holds and every computed and found row holds.

What it does NOT read: the words around a figure on the page (whether "4.0 times" means what the
sentence says); whether a found line means what the sentence takes from it; whether a recipe is
the right arithmetic for the sentence, which a reader audits in scripts/writeup_recipes.csv; the
unheld rows beyond printing them. It never writes. Standard library only.

Expressions. Strings are in single quotes; two single quotes stand for one. Numbers are plain
(100, 1e9). FILE is a path from the root. Readers (each value a number):
  mean(FILE, RUN)            mean real time in ns of benchmark RUN (its "mean" aggregate, or its
                             one run), as the docs tool's ratio and time_ms kinds read it
  cv(FILE, RUN)              percent: sample standard deviation over mean of RUN's repetitions
  field(FILE, 'KEY')         a header line "KEY: value"; 'WORKLOAD;KEY' a line "KEY value" of
                             @section aad_WORKLOAD (the docs tool's field kind)
  cell(FILE, 'TABLE;ROW;COL')  a cell of @section report_TABLE (the docs tool's cell kind)
  rss(FILE, 'WORKLOAD;VARIANT')  bytes of the line "peak_rss VARIANT N" of @section aad_WORKLOAD
  cache(FILE, LEVEL, 'TYPE') bytes of the cache of that level and type in the benchmark context
  number(FILE, 'WORDS')      the number at {} where WORDS match exactly one line of FILE ({*}
                             stands for any other number; thousands commas are dropped)
  rowcount(FILE, 'TABLE', 'PREFIX')  rows of @section report_TABLE whose name starts with PREFIX
  csvcell(FILE, 'ID', 'COLUMN')  a cell of a CSV whose lines starting "#" are comments, by its
                             "id" column
  csvcount(FILE, 'COLUMN', 'VALUE')  rows of such a CSV whose COLUMN is VALUE ('' and '': all)
  tablecount('KIND')         rows of results/writeup-figures.csv: 'all', 'literal', 'computed'
  recipecount('CLASS')       rows of scripts/writeup_recipes.csv of that class
Operations:
  sum(x, y, ...)  difference(x, y) = x - y  product(x, y, ...)  quotient(x, y) = x / y
  min(x, y, ...)  max(x, y, ...)  hypot(x, y) = sqrt(x^2 + y^2)  share(x, y) = 100 x / y
  excess(x, y) = 100 (x / y - 1)  complement(x) = 100 (1 - x)  magnitude(x) = |x|
  rate(n, ns) = n 1e9 / ns

Exit codes: 0 every row holds, 1 a row does not hold or lacks a recipe, or a recipe lacks a row,
2 a file could not be read.
"""
import argparse
import csv
import json
import math
import os
import re
import sys

FIGURES = "results/writeup-figures.csv"
RECIPES = "scripts/writeup_recipes.csv"
CLASSES = ("computed", "found", "unheld")
NUMBER = r"[0-9][0-9,]*(?:\.[0-9]+)?(?:e[+-]?[0-9]+)?"
BEFORE = r"(?<![0-9.,])"
AFTER = r"(?![0-9]|[.,][0-9])"


class Unreadable(Exception):
    """A file the recipes name cannot be read."""


class Fails(Exception):
    """A recipe that cannot be evaluated, or a source that does not have what it names."""


class Tree:
    def __init__(self, root):
        self.root = root
        self.texts = {}

    def text(self, path):
        if path not in self.texts:
            try:
                with open(os.path.join(self.root, path), encoding="utf-8") as file:
                    self.texts[path] = file.read()
            except OSError as error:
                raise Unreadable(f"cannot read {path}: {error}") from error
        return self.texts[path]

    def csv(self, path):
        lines = [line for line in self.text(path).split("\n") if line and not line.startswith("#")]
        return list(csv.DictReader(lines))

    def sections(self, path):
        head, out, name, body = [], {}, None, []
        for line in self.text(path).split("\n"):
            if line.startswith("@section "):
                if name is not None:
                    out[name] = body
                name, body = line[len("@section ") :].strip(), []
            elif name is None:
                head.append(line)
            else:
                body.append(line)
        if name is not None:
            out[name] = body
        return head, out

    def section(self, path, name):
        sections = self.sections(path)[1]
        if name not in sections:
            raise Fails(f"{path} has no @section {name}")
        return sections[name]


def as_number(text, what):
    try:
        return float(text.replace(",", ""))
    except ValueError:
        raise Fails(f"{what} is {text!r}, not a number") from None


def benchmarks(tree, path):
    try:
        return json.loads("\n".join(tree.section(path, "benchmark_json")))
    except ValueError as error:
        raise Fails(f"{path}: the benchmark JSON does not parse: {error}") from None


def runs_of(tree, path, run):
    out = []
    for entry in benchmarks(tree, path)["benchmarks"]:
        name = entry.get("run_name", "")
        if name == run or name.startswith(run + "/"):
            out.append(entry)
    return out


def read_mean(tree, path, run):
    entries = runs_of(tree, path, run)
    means = [e for e in entries if e.get("aggregate_name") == "mean"]
    plain = [e for e in entries if "aggregate_name" not in e]
    chosen = means[0] if means else (plain[0] if len(plain) == 1 else None)
    if chosen is None:
        raise Fails(f"{path}: benchmark {run} has no mean and not one run")
    if chosen.get("time_unit") != "ns":
        raise Fails(f"{path}: benchmark {run} is not in ns")
    return float(chosen["real_time"])


def read_cv(tree, path, run):
    times = [float(e["real_time"]) for e in runs_of(tree, path, run) if "aggregate_name" not in e]
    if len(times) < 2:
        raise Fails(f"{path}: benchmark {run} has {len(times)} repetitions")
    mean = sum(times) / len(times)
    sd = math.sqrt(sum((x - mean) ** 2 for x in times) / (len(times) - 1))
    return 100 * sd / mean


def read_field(tree, path, spec):
    parts = spec.split(";")
    if len(parts) == 1:
        for line in tree.sections(path)[0]:
            if line.startswith(spec + ": "):
                return as_number(line[len(spec) + 2 :], f"{path} header {spec}")
        raise Fails(f"{path} has no header {spec}")
    workload, key = parts
    for line in tree.section(path, "aad_" + workload):
        if line.startswith(key + " "):
            return as_number(line[len(key) + 1 :], f"{path} {spec}")
    raise Fails(f"{path} has no field {spec}")


def report_rows(tree, path, table):
    body = tree.section(path, "report_" + table)
    columns = [line.split(" ")[1] for line in body if line.startswith("column ")]
    rows = [line.split(" ")[1:] for line in body if line.startswith("row ")]
    return columns, rows


def read_cell(tree, path, spec):
    table, row, column = spec.split(";")
    columns, rows = report_rows(tree, path, table)
    if column not in columns:
        raise Fails(f"{path}: table {table} has no column {column}")
    for cells in rows:
        if cells[0] == row:
            return as_number(cells[1 + columns.index(column)], f"{path} cell {spec}")
    raise Fails(f"{path}: table {table} has no row {row}")


def read_rss(tree, path, spec):
    workload, variant = spec.split(";")
    for line in tree.section(path, "aad_" + workload):
        parts = line.split(" ")
        if len(parts) == 3 and parts[0] == "peak_rss" and parts[1] == variant:
            return as_number(parts[2], f"{path} peak_rss {variant}")
    raise Fails(f"{path} has no peak_rss {variant} for {workload}")


def read_cache(tree, path, level, kind):
    for cache in benchmarks(tree, path)["context"].get("caches", []):
        if cache.get("level") == level and cache.get("type") == kind:
            return float(cache["size"])
    raise Fails(f"{path} has no level {level:g} {kind} cache")


def one_line(tree, path, words, figure=None):
    """The one line of path that WORDS match; {} is the figure as written (or any number when no
    figure is given, captured); {*} is any number. Returns the captured text, or the line."""
    # A number is bounded by the words' own characters beside it; where the words give none (at
    # their start or end, or beside {*}), it must not run on into a longer number.
    pattern = ""
    pieces = re.split(r"(\{\*?\})", words)
    for at, piece in enumerate(pieces):
        if piece in ("{}", "{*}"):
            middle = "(" + NUMBER + ")" if piece == "{}" and figure is None else NUMBER
            if piece == "{}" and figure is not None:
                middle = re.escape(figure)
            before = BEFORE if not pieces[at - 1] else ""
            after = AFTER if at + 1 == len(pieces) or not pieces[at + 1] else ""
            pattern += before + middle + after
        else:
            pattern += re.escape(piece)
    if words.count("{}") != 1:
        raise Fails(f"the words {words!r} need exactly one {{}}")
    compiled = re.compile(pattern)
    hits = [m for m in (compiled.search(line) for line in tree.text(path).split("\n")) if m]
    if len(hits) != 1:
        raise Fails(f"the words {words!r} match {len(hits)} lines of {path}, not one")
    return hits[0].group(1) if figure is None else hits[0].group(0)


def read_number(tree, path, words):
    return as_number(one_line(tree, path, words), f"{path}: the number of {words!r}")


def read_rowcount(tree, path, table, prefix):
    rows = report_rows(tree, path, table)[1]
    return float(sum(1 for cells in rows if cells[0].startswith(prefix)))


def read_csvcell(tree, path, ident, column):
    for row in tree.csv(path):
        if row.get("id") == ident:
            if column not in row:
                raise Fails(f"{path} has no column {column}")
            return as_number(row[column], f"{path} {ident} {column}")
    raise Fails(f"{path} has no row {ident}")


def read_csvcount(tree, path, column, value):
    rows = tree.csv(path)
    return float(len(rows) if column == "" else sum(1 for r in rows if r.get(column) == value))


def read_tablecount(tree, kind):
    rows = tree.csv(FIGURES)
    if kind == "all":
        return float(len(rows))
    if kind in ("literal", "computed"):
        return float(sum(1 for r in rows if (r["kind"] == "literal") == (kind == "literal")))
    raise Fails(f"tablecount of {kind!r}")


def read_recipecount(tree, kind):
    return float(sum(1 for r in tree.csv(RECIPES) if r["class"] == kind))


def need(n):
    def check(args):
        if len(args) != n:
            raise Fails(f"{len(args)} arguments where {n} are needed")
        return args

    return check


def some(args):
    if not args:
        raise Fails("no arguments")
    return args


def nonzero(x):
    if x == 0:
        raise Fails("a division by zero")
    return x


# name: (argument types, function), "s" a string and "n" a number. Operations take numbers.
READERS = {
    "mean": ("ss", read_mean),
    "cv": ("ss", read_cv),
    "field": ("ss", read_field),
    "cell": ("ss", read_cell),
    "rss": ("ss", read_rss),
    "cache": ("sns", read_cache),
    "number": ("ss", read_number),
    "rowcount": ("sss", read_rowcount),
    "csvcell": ("sss", read_csvcell),
    "csvcount": ("sss", read_csvcount),
    "tablecount": ("s", read_tablecount),
    "recipecount": ("s", read_recipecount),
}
OPERATIONS = {
    "sum": lambda a: sum(some(a)),
    "difference": lambda a: need(2)(a)[0] - a[1],
    "product": lambda a: math.prod(some(a)),
    "quotient": lambda a: need(2)(a)[0] / nonzero(a[1]),
    "min": lambda a: min(some(a)),
    "max": lambda a: max(some(a)),
    "hypot": lambda a: math.hypot(*need(2)(a)),
    "share": lambda a: 100 * need(2)(a)[0] / nonzero(a[1]),
    "excess": lambda a: 100 * (need(2)(a)[0] / nonzero(a[1]) - 1),
    "complement": lambda a: 100 * (1 - need(1)(a)[0]),
    "magnitude": lambda a: abs(need(1)(a)[0]),
    "rate": lambda a: need(2)(a)[0] * 1e9 / nonzero(a[1]),
}
TOKEN = re.compile(r"\s*(?:(?P<str>'(?:[^']|'')*')|(?P<num>[0-9][0-9.]*(?:e[+-]?[0-9]+)?)"
                   r"|(?P<name>[a-z]+)|(?P<punct>[(),]))")  # fmt: skip


def tokens(text):
    out, at = [], 0
    while at < len(text.rstrip()):
        match = TOKEN.match(text, at)
        if not match:
            raise Fails(f"the recipe cannot be read at {text[at:at + 20]!r}")
        kind = match.lastgroup
        value = match.group(kind)
        if kind == "str":
            value = value[1:-1].replace("''", "'")
        out.append((kind, value))
        at = match.end()
    return out


def evaluate(tree, text):
    """The value of a computed recipe. A small parser over the readers and operations above."""
    items = tokens(text)
    at = 0

    def take(kind=None, value=None):
        nonlocal at
        if at >= len(items) or (kind and items[at][0] != kind) or (value and items[at][1] != value):
            raise Fails(f"the recipe {text!r} is not an expression")
        at += 1
        return items[at - 1]

    def expression():
        kind, value = take()
        if kind == "num":
            return float(value)
        if kind == "str":
            return value
        if kind != "name" or (value not in READERS and value not in OPERATIONS):
            raise Fails(f"{value!r} is neither a reader nor an operation")
        take("punct", "(")
        args = []
        if not (at < len(items) and items[at] == ("punct", ")")):
            args.append(expression())
            while at < len(items) and items[at] == ("punct", ","):
                take()
                args.append(expression())
        take("punct", ")")
        if value in READERS:
            types, read = READERS[value]
            given = "".join("s" if isinstance(a, str) else "n" for a in args)
            if given != types:
                raise Fails(f"{value} takes ({types}), not ({given})")
            return read(tree, *args)
        if any(isinstance(a, str) for a in args):
            raise Fails(f"{value} takes numbers")
        return float(OPERATIONS[value](args))

    result = expression()
    if at != len(items) or isinstance(result, str):
        raise Fails(f"the recipe {text!r} is not one expression")
    return result


def written(value, text, digits):
    """value written as text is written: its decimals (or digits "sig N"), its commas, no sign."""
    value = abs(value)
    if digits.startswith("sig "):
        figures = int(digits[4:])
        if value:
            value = round(value, figures - 1 - math.floor(math.log10(value)))
    decimals = len(text.split(".")[1]) if "." in text else 0
    out = f"{value:.{decimals}f}"
    if "," in text:
        whole, _, part = out.partition(".")
        out = f"{int(whole):,}" + ("." + part if part else "")
    return out


def page_lines(tree, page):
    """Line N of a page: the file's line N, or the cells of a CSV page's record N (header 1)."""
    if page.endswith(".csv"):
        records = list(csv.reader(tree.text(page).split("\n")[:-1]))
        return {n + 1: " ".join(cells) for n, cells in enumerate(records)}
    return {n + 1: line for n, line in enumerate(tree.text(page).split("\n"))}


def hold(tree, recipe):
    """None when the row holds, else why not."""
    text, kind, rule = recipe["text"], recipe["class"], recipe["recipe"]
    if kind == "computed":
        got = written(evaluate(tree, rule), text, recipe["digits"])
        return None if got == text else f"the files give {got}"
    if kind == "found":
        match = re.fullmatch(r"find\(('(?:[^']|'')*'), ('(?:[^']|'')*')\)", rule.strip())
        if not match:
            raise Fails(f"a found recipe is find(FILE, 'WORDS'), not {rule!r}")
        path, words = (s[1:-1].replace("''", "'") for s in match.groups())
        one_line(tree, path, words, text)
        return None
    return None


def run(root):
    tree = Tree(root)
    try:
        figures = tree.csv(FIGURES)
        recipes = tree.csv(RECIPES)
    except Unreadable as error:
        print(f"check_writeup_figures: could not run: {error}", file=sys.stderr)
        return 2
    failures = []
    literal = {}
    for row in figures:
        if row["kind"] == "literal":
            literal.setdefault((row["page"], row["line"], row["text"]), []).append(row)
    keyed = {}
    for recipe in recipes:
        keyed.setdefault((recipe["page"], recipe["line"], recipe["text"]), []).append(recipe)
    for key in sorted(set(literal) | set(keyed)):
        rows, have = len(literal.get(key, [])), len(keyed.get(key, []))
        where = f'{key[0]}:{key[1]} "{key[2]}"'
        if rows > have:
            failures.append(
                f"{where}: a literal row without a recipe ({rows} rows, {have} recipes)"
            )
        if have > rows:
            failures.append(
                f"{where}: a recipe without a literal row ({have} recipes, {rows} rows)"
            )
    counts = {kind: 0 for kind in CLASSES}
    unheld = {}
    for recipe in recipes:
        where = f'{recipe["page"]}:{recipe["line"]} "{recipe["text"]}"'
        kind = recipe["class"]
        if kind not in CLASSES:
            failures.append(f"{where}: the class {kind!r} is none of {', '.join(CLASSES)}")
            continue
        counts[kind] += 1
        try:
            lines = page_lines(tree, recipe["page"])
            line = lines.get(int(recipe["line"]), "")
            if not re.search(BEFORE + re.escape(recipe["text"]) + AFTER, line):
                failures.append(f"{where}: the figure does not stand on its page line")
            why = hold(tree, recipe)
        except Unreadable as error:
            print(f"check_writeup_figures: could not run: {error}", file=sys.stderr)
            return 2
        except (Fails, ValueError, KeyError, IndexError) as error:
            why = str(error)
        if why:
            failures.append(f"{where}: {why}")
        if kind == "unheld":
            unheld[recipe["recipe"]] = unheld.get(recipe["recipe"], 0) + 1
            print(f"check_writeup_figures: unheld {where}: {recipe['recipe']}")
    by_why = ", ".join(f"{why} {n}" for why, n in sorted(unheld.items()))
    print(f"check_writeup_figures: {len(recipes)} recipes for {sum(map(len, literal.values()))}"
          f" literal rows: computed {counts['computed']}, found {counts['found']},"
          f" unheld {counts['unheld']} ({by_why})")  # fmt: skip
    for failure in failures:
        print(f"check_writeup_figures: FAILED {failure}")
    if failures:
        print(f"check_writeup_figures: FAILED, {len(failures)} rows do not hold")
        return 1
    print("check_writeup_figures: every computed and found row holds")
    return 0


def main():
    parser = argparse.ArgumentParser(description="Holds the write-up's literal figures.")
    default_root = os.path.dirname(os.path.dirname(os.path.realpath(__file__)))
    parser.add_argument("--root", default=default_root, help="repository root")
    return run(parser.parse_args().root)


if __name__ == "__main__":
    sys.exit(main())
