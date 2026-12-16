#!/bin/sh
# Builds the GitHub Pages site in docs/: the build sheet (board.html) as index.html,
# with a link to the config app (web/dist/index.html) as config.html.
set -e
cd "$(dirname "$0")"
(cd web && npm run build >/dev/null)
mkdir -p docs
cp web/dist/index.html docs/config.html
python3 - <<'PY'
s = open("board.html").read()
link = ('<p style="font:14px system-ui,sans-serif;margin:12px 16px">'
        '<a href="config.html">Config app: MiniLab assignments and presets</a> · '
        '<a href="https://github.com/eugeniol/misso">Source on GitHub</a></p>\n')
i = s.index(">", s.index("<body")) + 1
open("docs/index.html", "w").write(s[:i] + "\n" + link + s[i:])
PY
touch docs/.nojekyll
echo "docs/ updated"
