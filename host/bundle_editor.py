# SPDX-License-Identifier: MPL-2.0
"""The web editor and librarian as one HTML page: web/editor/index.html with its style sheet and scripts put inside it.

    python3 host/bundle_editor.py                 writes web/fractalscope-editor.html
    python3 host/bundle_editor.py OUT.html        writes OUT.html (host/run.sh: to check the committed one is up to date)

The page needs nothing beside it: open the file in Chrome or Edge (double-click it, or put it on any web host), press
Connect FM-1 and allow MIDI with SysEx. web/editor/ stays the source; run this after changing anything in it."""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "web", "editor")
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "web", "fractalscope-editor.html")


def read(name):
    with open(os.path.join(SRC, name), encoding="utf-8") as f:
        return f.read()


def script(m):
    js = read(m.group(1)).replace("</script", "<\\/script")   # (a "</script" inside would end the element early)
    return "<script>\n/* web/editor/" + m.group(1) + " */\n" + js.rstrip("\n") + "\n</script>"


html = read("index.html")
html, n_css = re.subn(r'<link rel="stylesheet" href="([^"]+)">',
                      lambda m: "<style>\n/* web/editor/" + m.group(1) + " */\n" + read(m.group(1)).rstrip("\n") + "\n</style>",
                      html)
html, n_js = re.subn(r'<script src="([^"]+)"></script>', script, html)
if n_css != 1 or n_js != 3:
    sys.exit(f"bundle_editor: expected 1 style sheet and 3 scripts in web/editor/index.html, found {n_css} and {n_js}")
html = html.replace("<!-- SPDX-License-Identifier: MPL-2.0 -->",
                    "<!-- SPDX-License-Identifier: MPL-2.0 -->\n<!-- Made from web/editor/ by host/bundle_editor.py: edit those, "
                    "not this file. -->", 1)
with open(OUT, "w", encoding="utf-8", newline="\n") as f:
    f.write(html)
