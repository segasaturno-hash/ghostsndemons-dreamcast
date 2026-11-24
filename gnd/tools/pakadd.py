#!/usr/bin/env python3
"""Anade o sustituye ficheros de texto en un pak.
Uso: pakadd.py <pak entrada> <pak salida> nombre=contenido ...   (\\n en el contenido = salto de linea)"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pakutil import append_files
files = []
for a in sys.argv[3:]:
    n, c = a.split('=', 1)
    files.append((n, c.replace('\\n', '\n').encode('latin-1')))
append_files(sys.argv[1], sys.argv[2], files)
print('->', sys.argv[2], ', '.join(n for n, _ in files))
