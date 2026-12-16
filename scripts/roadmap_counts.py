#!/usr/bin/env python3
"""Recomputes the summary counts of the Clip Studio parity phase in
docs/ROADMAP.md from its G-id rows (status column: ⬜ missing, 🔶 partly
there, ✅ done). Run after changing any status cell:

    python3 scripts/roadmap_counts.py          # rewrite the summary table
    python3 scripts/roadmap_counts.py --check  # exit 1 if it is stale
"""

import re
import sys
from pathlib import Path

ROADMAP = Path(__file__).resolve().parent.parent / "docs" / "ROADMAP.md"
STATUSES = ["⬜", "🔶", "✅"]
PRIORITIES = ["High", "Medium", "Low"]


def main() -> int:
    text = ROADMAP.read_text(encoding="utf-8")
    counts = {p: {s: 0 for s in STATUSES} for p in PRIORITIES}
    priority = None
    for line in text.splitlines():
        m = re.match(r"^### (High|Medium|Low) priority", line)
        if m:
            priority = m.group(1)
            continue
        if line.startswith("## "):
            priority = None
        m = re.match(r"^\| G\d+ \|", line)
        if m and priority:
            cells = [c.strip() for c in line.strip().strip("|").split("|")]
            status = cells[3] if len(cells) > 3 else ""
            if status in STATUSES:
                counts[priority][status] += 1
    rows = [
        "| Priority | Items | ⬜ | 🔶 | ✅ |",
        "|---|---|---|---|---|",
    ]
    for p in PRIORITIES:
        c = counts[p]
        rows.append(f"| {p} | {sum(c.values())} | {c['⬜']} | {c['🔶']} | {c['✅']} |")
    total = {s: sum(counts[p][s] for p in PRIORITIES) for s in STATUSES}
    rows.append(f"| All | {sum(total.values())} | {total['⬜']} | {total['🔶']} | {total['✅']} |")
    table = "\n".join(rows) + "\n"

    pattern = re.compile(r"\| Priority \| Items \| ⬜ \| 🔶 \| ✅ \|\n(?:\|.*\|\n)+")
    if not pattern.search(text):
        print("summary table not found", file=sys.stderr)
        return 2
    new = pattern.sub(table, text, count=1)
    # Headings "### High priority (N)" follow the row counts too.
    for p in PRIORITIES:
        new = re.sub(rf"^### {p} priority \(\d+\)", f"### {p} priority ({sum(counts[p].values())})",
                     new, count=1, flags=re.M)
    if "--check" in sys.argv:
        if new != text:
            print("docs/ROADMAP.md summary counts are stale: run scripts/roadmap_counts.py")
            return 1
        return 0
    ROADMAP.write_text(new, encoding="utf-8")
    print(table, end="")
    return 0


if __name__ == "__main__":
    sys.exit(main())
