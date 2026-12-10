"""
Regenerates the "standard table row types" section of types/msi.d.ts from
src/msi/StandardSchema.generated.inc.

Usage: python tools/gen-dts.py
"""
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INC = os.path.join(ROOT, "src", "msi", "StandardSchema.generated.inc")
DTS = os.path.join(ROOT, "types", "msi.d.ts")

LINE = re.compile(r'KOMPOU_COLUMN\("([^"]*)", "([^"]*)", 0x([0-9A-F]+), "([^"]*)", "([^"]*)", "([^"]*)", "([^"]*)", "([^"]*)", "([^"]*)", "([^"]*)"\)')


def main():
    tables = {}
    order = []
    with open(INC, encoding="utf-8") as f:
        for line in f:
            m = LINE.match(line.strip())
            if not m:
                continue
            table, col, typ = m.group(1), m.group(2), int(m.group(3), 16)
            if table.startswith("_"):
                continue
            if table not in tables:
                tables[table] = []
                order.append(table)
            tables[table].append((col, typ, m.group(9), m.group(10), m.group(7)))

    out = ["  // BEGIN GENERATED TABLES", "  export interface StandardTables {"]
    for t in order:
        out.append(f"    {t}: {t}Row;")
    out.append("  }")
    for t in order:
        out.append(f"  /** {t} table row. */")
        out.append(f"  export type {t}Row = {{")
        for col, typ, category, sset, keytable in tables[t]:
            nullable = bool(typ & 0x1000)
            if typ & 0x0800:
                ts = "string" if typ & 0x0400 else "{ file: string }"
            else:
                ts = "number"
            if sset and ts == "string":
                ts = " | ".join(f'"{v}"' for v in sset.split(";"))
            notes = []
            if typ & 0x2000:
                notes.append("primary key")
            if category:
                notes.append(category)
            if keytable:
                notes.append("-> " + keytable)
            doc = f"/** {', '.join(notes)} */ " if notes else ""
            opt = "?" if nullable else ""
            nul = " | null" if nullable else ""
            out.append(f"    {doc}{col}{opt}: {ts}{nul};")
        out.append("  };")
    out.append("  // END GENERATED TABLES")

    with open(DTS, encoding="utf-8") as f:
        text = f.read()
    start = text.index("  // BEGIN GENERATED TABLES")
    end = text.index("  // END GENERATED TABLES") + len("  // END GENERATED TABLES")
    text = text[:start] + "\n".join(out) + text[end:]
    with open(DTS, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print(f"wrote {len(order)} table types to {DTS}")


if __name__ == "__main__":
    main()
