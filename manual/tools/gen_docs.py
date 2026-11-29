#!/usr/bin/env python3
"""Copy the server's Markdown notes (../docs) into gen/md/ for the manual's
reference chapters (chapters/15-*.typ ...), which render them with cmarker.

The first `# Title` line goes (the chapter's title is the page's heading, set
in chapters.typ) and a link to another note, `x.md`, points at that note's page
(`<slug>.html`). Nothing else is changed: the notes stay the source, edited in
docs/, and gen/md/ is rebuilt from them (it is not committed)."""
import pathlib, re, sys

root = pathlib.Path(__file__).resolve().parents[1]
docs = root.parent / "docs"
out = root / "gen" / "md"
out.mkdir(parents=True, exist_ok=True)

# the note (relative to docs/) -> the chapter it becomes (chapters.typ)
NOTES = {
    "hosting.md": "15-hosting",
    "host-commands.md": "16-host-commands",
    "rcon.md": "17-rcon",
    "map-memory.md": "18-map-memory",
    "bots.md": "19-bots-design",
    "plan-075-server.md": "20-plan-075-server",
    "protocol-1.0.md": "21-protocol-1-0",
    "implementers/README.md": "22-implementers",
    "implementers/client-1.0.md": "23-implementers-client-1-0",
    "implementers/server-1.0.md": "24-implementers-server-1-0",
    "implementers/client-0.75.md": "25-implementers-client-0-75",
    "implementers/server-0.75.md": "26-implementers-server-0-75",
}
by_name = {pathlib.PurePath(k).name: v for k, v in NOTES.items()}
by_name["README.md"] = NOTES["implementers/README.md"]

bad = 0
for note, slug in NOTES.items():
    src = docs / note
    if not src.exists():
        print(f"missing {src}", file=sys.stderr)
        bad += 1
        continue
    text = src.read_text()
    text = re.sub(r"\A# [^\n]*\n+", "", text, count=1)

    def link(m):
        name = pathlib.PurePath(m.group(2)).name
        if name in by_name:
            return f"{m.group(1)}({by_name[name]}.html{m.group(3) or ''})"
        return m.group(0)

    text = re.sub(r"(\[[^\]]*\])\(([^)\s#]+\.md)(#[^)\s]*)?\)", link, text)
    (out / f"{slug}.md").write_text(text)
print(f"gen/md: {len(NOTES) - bad} notes")
sys.exit(1 if bad else 0)
