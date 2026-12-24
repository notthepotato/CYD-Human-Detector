#!/bin/sh
# Makes the screen's fonts (include/fonts/) from Liberation Sans, whose license (SIL OFL) suits a
# product. The fonts that come with Adafruit GFX are made from GNU FreeFont, which is GPL.
#
#   sudo apt install fonts-liberation libfreetype-dev pkg-config
#   tools/make_fonts.sh "path/to/Adafruit GFX Library" [folder with LiberationSans-*.ttf]
set -e
gfx=${1:?"usage: tools/make_fonts.sh path/to/Adafruit-GFX-Library [font folder]"}
ttf=${2:-/usr/share/fonts/truetype/liberation}
out=$(dirname "$0")/../include/fonts
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cc -O1 "$gfx/fontconvert/fontconvert.c" -o "$work/fontconvert" $(pkg-config --cflags --libs freetype2)

make_font() {  # name, style, points
  "$work/fontconvert" "$ttf/LiberationSans-$2.ttf" "$3" > "$work/font"
  {
    echo "// $1: Liberation Sans $2 at $3 pt as an Adafruit GFX font, made by tools/make_fonts.sh."
    echo "// Digitized data copyright (c) 2010 Google Corporation; copyright (c) 2012 Red Hat, Inc."
    echo "// SIL Open Font License 1.1: include/fonts/OFL.txt"
    echo "#pragma once"
    echo "#include <Adafruit_GFX.h>"
    echo
    sed "s/LiberationSans[_-]$2$3pt7b/$1/g" "$work/font"
  } > "$out/$1.h"
}
make_font Sans9 Regular 9
make_font SansBold9 Bold 9
make_font SansBold12 Bold 12
make_font SansBold18 Bold 18
