#!/usr/bin/env python3
"""Generate a UMLet .uxf test diagram with N class boxes and ~N relations.
Usage: gen_bench.py N out.uxf"""
import math, sys
n = int(sys.argv[1]); out = sys.argv[2]
cols = max(1, int(math.sqrt(n)))
parts = ['<?xml version="1.0" encoding="UTF-8" standalone="no"?>\n<diagram program="umlet" version="15.1">\n  <zoom_level>10</zoom_level>\n']
def el(i, x, y, w, h, text, pts=None):
    ident = "Relation" if pts else "UMLClass"
    extra = "<additional_attributes>%s</additional_attributes>" % pts if pts else "<additional_attributes/>"
    parts.append("  <element>\n    <id>%s</id>\n    <coordinates>\n      <x>%d</x>\n      <y>%d</y>\n      <w>%d</w>\n      <h>%d</h>\n    </coordinates>\n    <panel_attributes>%s</panel_attributes>\n    %s\n  </element>\n" % (ident, x, y, w, h, text, extra))
for i in range(n):
    cx, cy = (i % cols)*200, (i // cols)*140
    el(i, cx, cy, 140, 90, "Class%d\n--\n-id: int\n-name: String\n--\n+run(): void" % i)
    if i % cols != cols - 1:
        el(i, cx + 130, cy + 35, 80, 20, "lt=&lt;-", "10.0;10.0;70.0;10.0")
parts.append("</diagram>\n")
open(out, "w").write("".join(parts))
print("wrote", out, n, "classes")
