#!/usr/bin/env python3
"""Lista os T("...") do código que ainda não estão em i18n/en.tsv."""
import pathlib, re
raiz = pathlib.Path(__file__).resolve().parent.parent
feitos = set()
for l in (raiz / "i18n" / "en.tsv").read_text(encoding="utf-8").splitlines():
    if l.strip() and not l.startswith("#"):
        feitos.add(l.split("\t")[0])
re_t = re.compile(r'\bT\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)\)', re.S)
vistos = []
for f in sorted((raiz / "src").glob("*.cpp")):
    for m in re_t.finditer(f.read_text(encoding="utf-8")):
        partes = re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(1))
        s = "".join(partes)
        if s not in feitos and s not in vistos:
            vistos.append(s)
for s in vistos:
    print(s)
