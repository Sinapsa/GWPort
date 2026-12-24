"""Turns CHANGELOG.md into a header for the launcher's Changes page.

    py -3.11 tools/changelog2h.py res/changelog_short.md <out.h>

"## " lines become headings ('H'), "- " lines bullets ('B'), other text lines
paragraphs ('P'); the "# " title is dropped. Non-ASCII goes out as \\u escapes.
"""
import sys


def wide(s):
    out = []
    for ch in s:
        if ch in '\\"':
            out.append("\\" + ch)
        elif ord(ch) < 128:
            out.append(ch)
        else:
            out.append("\\u%04x" % ord(ch))
    return 'L"' + "".join(out) + '"'


rows = []
for line in open(sys.argv[1], encoding="utf-8"):
    line = line.strip()
    if not line or line.startswith("# "):
        continue
    if line.startswith("## "):
        rows.append(("H", line[3:]))
    elif line.startswith("- "):
        rows.append(("B", line[2:]))
    else:
        rows.append(("P", line))
with open(sys.argv[2], "w", newline="\n") as f:
    f.write("/* Generated from res/changelog_short.md by tools/changelog2h.py - do not edit. */\n")
    f.write("static const struct { char kind; const wchar_t *text; } changelog[] = {\n")
    for k, t in rows:
        f.write("    {'%s', %s},\n" % (k, wide(t.replace("**", "").replace("`", ""))))
    f.write("};\n")
