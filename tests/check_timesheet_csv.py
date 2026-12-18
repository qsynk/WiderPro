"""Read the exported sample as CSV, including the two kinds of embedded line break."""

import csv
import sys
from pathlib import Path

with Path(sys.argv[1]).open(encoding="utf-8-sig", newline="") as stream:
    header, *rows = csv.reader(stream, strict=True)

assert len(rows) == 5 and all(len(row) == len(header) for row in rows)
assert header[4] == '1 線,"あ" / Cel'
assert [row[0] for row in rows] == ["1", "2", "3", "4", "5"]
assert all(row[1] == "23.976" for row in rows)
assert rows[0][2:4] == ["Ren,蓮", '「Hi, "A"」\n次']
assert rows[1][4:9] == ['A,"01"', "hold", "K", "2", "口,開"]
assert [row[5] for row in rows] == ["start", "hold", "blank", "start", "blank"]
assert rows[2][-2:] == ["PAN →", "a\r\nb"]
print("Verified five exposure rows and quoted Unicode fields")
