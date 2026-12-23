#!/usr/bin/env python3
"""Read-only naming convention check for Python, TypeScript, and C++ sources.

Python declarations are checked with ast. TypeScript declarations are scanned
after comments and strings are masked. C++ declarations use the existing
libclang AST checker. No source is rewritten.
"""
from __future__ import annotations

import argparse
import ast
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SKIP = {".git", ".build", ".dist", "build", "dist", "node_modules", "third_party", "vendor", "orm", "__pycache__"}
PY_EXT = {".py"}
TS_EXT = {".ts", ".tsx"}
CPP_EXT = {".cpp", ".cc", ".cxx", ".hpp", ".h", ".hh", ".hxx"}
SNAKE = re.compile(r"^[a-z][a-z0-9]*(_[a-z0-9]+)*$")
PASCAL = re.compile(r"^[A-Z][A-Za-z0-9]*$")
CAMEL = re.compile(r"^[a-z][A-Za-z0-9]*$")


def files_for(root: Path, extensions: set[str]) -> list[Path]:
    source = [root] if root.is_file() else root.rglob("*")
    return sorted(p for p in source if p.is_file() and p.suffix in extensions and not any(x in SKIP for x in p.parts))


def report(path: Path, line: int, name: str, expected: str) -> None:
    print(f"{path.relative_to(ROOT)}:{line}: {name!r} should follow {expected}")


class PythonNames(ast.NodeVisitor):
    def __init__(self, path: Path):
        self.path = path
        self.violations = 0
        self.scope: list[str] = []

    def check(self, name: str, line: int, rule: str) -> None:
        valid = {"type": PASCAL, "function": CAMEL, "variable": SNAKE, "argument": re.compile(r"^t_[a-z][a-z0-9]*(?:_[a-z0-9]+)*$"), "pointer": re.compile(r"^p_[a-z][a-z0-9]*(?:_[a-z0-9]+)*$")}[rule]
        if not valid.fullmatch(name):
            report(self.path, line, name, rule)
            self.violations += 1

    def visit_ClassDef(self, node: ast.ClassDef) -> None:
        self.check(node.name, node.lineno, "type")
        self.generic_visit(node)

    def visit_FunctionDef(self, node: ast.FunctionDef | ast.AsyncFunctionDef) -> None:
        self.check(node.name, node.lineno, "function")
        for arg in (*node.args.posonlyargs, *node.args.args, *node.args.kwonlyargs):
            if arg.arg not in {"self", "cls"}:
                self.check(arg.arg, arg.lineno, "argument")
        if node.args.vararg and node.args.vararg.arg not in {"args"}:
            self.check(node.args.vararg.arg, node.args.vararg.lineno, "argument")
        if node.args.kwarg and node.args.kwarg.arg not in {"kwargs"}:
            self.check(node.args.kwarg.arg, node.args.kwarg.lineno, "argument")
        self.generic_visit(node)

    visit_AsyncFunctionDef = visit_FunctionDef

    def visit_Name(self, node: ast.Name) -> None:
        if isinstance(node.ctx, (ast.Store, ast.Param)) and not (node.id.startswith("__") and node.id.endswith("__")):
            self.check(node.id, node.lineno, "variable")


def python_check(path: Path) -> int:
    try:
        tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    except (OSError, SyntaxError) as exc:
        print(f"{path}: cannot parse Python: {exc}", file=sys.stderr)
        return 1
    checker = PythonNames(path)
    checker.visit(tree)
    return checker.violations


def mask_noncode(text: str) -> str:
    # Keep newlines and character positions intact while masking comments and
    # quoted/template strings, avoiding false matches in examples/docstrings.
    pattern = re.compile(r"//[^\n]*|/\*[\s\S]*?\*/|(?:\"(?:\\.|[^\"\\])*\"|'(?:\\.|[^'\\])*'|`(?:\\.|[^`\\])*`)")
    return pattern.sub(lambda m: re.sub(r"[^\n]", " ", m.group()), text)


def typescript_check(path: Path) -> int:
    text = mask_noncode(path.read_text(encoding="utf-8", errors="replace"))
    findings: list[tuple[int, str, str]] = []
    patterns = [
        (re.compile(r"\b(?:class|interface|type|enum)\s+([A-Za-z_$][\w$]*)"), PASCAL, "type"),
        (re.compile(r"\b(?:function|(?:async\s+)?function)\s+([A-Za-z_$][\w$]*)"), CAMEL, "function"),
        (re.compile(r"\b(?:const|let|var)\s+([A-Za-z_$][\w$]*)"), SNAKE, "variable"),
        (re.compile(r"(?:^|[,({]\s*)([A-Za-z_$][\w$]*)\s*\??\s*:\s*[^;={}]+"), re.compile(r"^t_[a-z][a-z0-9]*(?:_[a-z0-9]+)*$"), "argument"),
    ]
    for regex, valid, label in patterns:
        for match in regex.finditer(text):
            name = match.group(1)
            if not valid.fullmatch(name):
                findings.append((text.count("\n", 0, match.start()) + 1, name, label))
    for line, name, expected in findings:
        report(path, line, name, expected)
    return len(findings)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="*", default=["sgrn"])
    parser.add_argument("--skip-cpp", action="store_true", help="check Python and TypeScript only")
    parser.add_argument("--compile-commands", help="compile_commands.json for accurate libclang parsing")
    args = parser.parse_args()
    roots = [(ROOT / item).resolve() for item in args.paths]
    total = 0
    for root in roots:
        for path in files_for(root, PY_EXT):
            total += python_check(path)
        for path in files_for(root, TS_EXT):
            total += typescript_check(path)
    if not args.skip_cpp:
        cpp = [str(p.relative_to(ROOT)) for root in roots for p in files_for(root, CPP_EXT)]
        if cpp:
            command = [sys.executable, str(ROOT / "scripts/stylecheck.py"), *cpp]
            if args.compile_commands:
                command.extend(["--compile-commands", args.compile_commands])
            result = subprocess.run(command, cwd=ROOT, check=False)
            total += max(result.returncode, 0)
    if total:
        print(f"Convention check failed: {total} violation(s).", file=sys.stderr)
        return 1
    print("Convention check passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
