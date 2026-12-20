#!/usr/bin/env python3
"""Gera src/traducao_en.inc a partir de i18n/en.tsv.

Cada linha do .tsv: texto em português <TAB> texto em inglês, os dois escritos como
no código C++ (\\n, \\t e \\" ficam como estão). Linhas vazias e com # são ignoradas.
"""
import pathlib

raiz = pathlib.Path(__file__).resolve().parent.parent
linhas = []
for n, l in enumerate((raiz / "i18n" / "en.tsv").read_text(encoding="utf-8").splitlines(), 1):
    if not l.strip() or l.startswith("#"):
        continue
    pt, en = l.split("\t")
    linhas.append(f'    {{"{pt}", "{en}"}},')
(raiz / "src" / "traducao_en.inc").write_text(
    "// gerado por tools/gerar_traducao.py a partir de i18n/en.tsv - não editar\n"
    "const Par PARES[] = {\n" + "\n".join(linhas) + "\n};\n", encoding="utf-8")
print(f"{len(linhas)} traduções")
