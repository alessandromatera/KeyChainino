#!/bin/sh
# Makes box-card.pdf (A4, six cards to cut) and box-card.png (a preview) from box-card.html.
# Print the PDF at 100 % ("Actual size"), one side, never "Fit to page".
set -e
cd "$(dirname "$0")"
CHROME="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
"$CHROME" --headless=new --disable-gpu --allow-file-access-from-files --no-pdf-header-footer \
  --virtual-time-budget=4000 --print-to-pdf=box-card.pdf "file://$PWD/box-card.html" 2>/dev/null
"$CHROME" --headless=new --disable-gpu --allow-file-access-from-files --hide-scrollbars \
  --force-device-scale-factor=2 --window-size=794,1123 --virtual-time-budget=4000 \
  --screenshot=box-card.png "file://$PWD/box-card.html#print" 2>/dev/null
echo "box-card.pdf and box-card.png written"
