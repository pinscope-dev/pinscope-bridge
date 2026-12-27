#!/bin/bash
# label.py's files as pictures and PDFs, with Chrome
cd "$(dirname "$0")" && python3 label.py; T=$(mktemp -d); U="file://$PWD"
c() { "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" --headless=new --user-data-dir="$T" --allow-file-access-from-files --hide-scrollbars --no-pdf-header-footer "$@" >/dev/null 2>&1; }
c --window-size=1440,1260 --screenshot="$PWD/mockup.png" "$U/mockup.html"; c --window-size=1440,1260 --screenshot="$PWD/mockup-white.png" "$U/mockup-white.html"
c --print-to-pdf="$PWD/print-1-1.pdf" "$U/print.html"; c --print-to-pdf="$PWD/label-dark.pdf" "$U/shop.html"; c --print-to-pdf="$PWD/label-plain.pdf" "$U/shop-plain.html"
rm -rf "$T" mockup*.html print.html shop.html shop-plain.html
