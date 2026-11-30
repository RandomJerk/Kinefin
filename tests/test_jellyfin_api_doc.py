#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""docs/jellyfin-api.md follows the server routes the client builds: a route added without its row, or a Used row whose route left the code, fails."""
from __future__ import annotations

import re
import unittest
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DOC = ROOT / "docs" / "jellyfin-api.md"
STATUSES = ("Used", "Possible addition", "Not needed", "Same as a used route", "Out of scope")


# The areas whose rows are all out of scope, by kind; every other area holds the rows of its OpenAPI tags that Kinefin covers or could cover
OUT_OF_SCOPE_AREAS = ("Server administration", "Live TV", "Music and books")


def area_rows() -> list[tuple[str, str, str, str, str]]:
    """Area, method, path, tag and status of every operation row, from the sections after the summary."""
    areas = DOC.read_text(encoding="utf-8").split("## Summary\n", 1)[1].split("\n## ")[1:]
    found = []
    for section in areas:
        area, body = section.split("\n", 1)
        for line in body.splitlines():
            cells = [cell.strip() for cell in line.strip().strip("|").split("|")]
            if len(cells) == 5 and cells[1].startswith("`/"):
                found.append((area, cells[0], cells[1].strip("`"), cells[2], cells[3]))
    return found


def rows() -> list[tuple[str, str, str]]:
    """Method, path and status of every operation row."""
    return [(method, path, status) for _, method, path, _, status in area_rows()]


def client_literals() -> list[str]:
    """The string literals of the code that talks to the server (src/api)."""
    text = "\n".join(p.read_text(encoding="utf-8") for p in sorted((ROOT / "src" / "api").glob("*.cpp")))
    return re.findall(r'"((?:[^"\\\n]|\\.)*)"', text)


def segment_pattern(segment: str) -> re.Pattern[str]:
    """A path segment of the spec as a pattern: a {parameter}, alone or inside the segment, matches any text"""
    return re.compile("^" + "".join(".+" if part.startswith("{") else re.escape(part) for part in re.split(r"(\{[^}]+\})", segment) if part) + "$")


def covers(path: str, route: list[str]) -> bool:
    """Whether the route pieces of a literal appear, in order and next to each other, among the segments of a spec path; the first piece has to land on a fixed segment, since a bare parameter would match any word"""
    segments = path.strip("/").split("/")
    patterns = [segment_pattern(s) for s in segments]
    return any(
        not re.fullmatch(r"\{[^}]+\}", segments[start])
        and start + len(route) <= len(patterns)
        and all(p.match(r) for p, r in zip(patterns[start:], route))
        for start in range(len(patterns))
    )


class JellyfinApiDoc(unittest.TestCase):
    def test_the_table_and_its_summary_agree(self) -> None:
        found = rows()
        self.assertGreater(len(found), 300, "the operations table was not found")
        self.assertEqual(len({(m, p) for m, p, _ in found}), len(found), "an operation is listed twice")
        self.assertTrue(all(s in STATUSES for _, _, s in found), {s for _, _, s in found} - set(STATUSES))
        summary = DOC.read_text(encoding="utf-8").split("## Summary\n", 1)[1].split("## ", 1)[0]
        counts = Counter(s for _, _, s in found)
        for status in STATUSES:
            self.assertIn(f"| {status} | {counts[status]} |", summary, status)
        self.assertIn(f"| Total | {len(found)} |", summary)

    def test_out_of_scope_rows_sit_in_their_kind_and_the_others_in_the_area_of_their_tag(self) -> None:
        area_of_tag: dict[str, set[str]] = {}
        for area, method, path, tag, status in area_rows():
            with self.subTest(method=method, path=path):
                self.assertEqual(status == "Out of scope", area in OUT_OF_SCOPE_AREAS, area)
            if area not in OUT_OF_SCOPE_AREAS:
                area_of_tag.setdefault(tag, set()).add(area)
        self.assertEqual({tag: areas for tag, areas in area_of_tag.items() if len(areas) > 1}, {}, "a tag is split across areas")
        headings = [line[3:] for line in DOC.read_text(encoding="utf-8").splitlines() if line.startswith("## ")]
        self.assertEqual(headings[-len(OUT_OF_SCOPE_AREAS):], list(OUT_OF_SCOPE_AREAS))

    def test_every_route_the_client_builds_has_a_used_row(self) -> None:
        used = [p for _, p, s in rows() if s == "Used"]
        missing = []
        for literal in client_literals():
            if not re.fullmatch(r"/[A-Z][\w./-]*", literal):
                continue
            route = [piece for piece in literal.strip("/").split("/") if piece]
            if not any(covers(path, route) for path in used):
                missing.append(literal)
        self.assertEqual(sorted(set(missing)), [], "routes built in src/api with no Used row in docs/jellyfin-api.md")

    def test_every_used_row_still_has_its_route_in_the_client(self) -> None:
        literals = client_literals()
        gone = []
        for method, path, status in rows():
            if status != "Used":
                continue
            # Each fixed part of the path (a segment, or the text around a parameter inside one) has to appear in some literal
            pieces = [part for segment in path.strip("/").split("/") for part in re.split(r"\{[^}]+\}", segment) if part.strip(".")]
            if not all(any(piece in literal for literal in literals) for piece in pieces):
                gone.append(f"{method} {path}")
        self.assertEqual(gone, [], "Used rows whose route pieces no longer appear in src/api")


if __name__ == "__main__":
    unittest.main()
