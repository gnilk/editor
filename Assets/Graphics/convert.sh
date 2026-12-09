#!/bin/sh
# The app icon, every size, from IconBase_Layers_1024x1024.png (usability-round.md §20, hitlist #84).
#
# The base has a bright green rounded frame - the same thing Cmd+Tab draws around the selected app, so GoatEdit always
# looked picked. Here: the frame is painted as the plate, the plate made opaque, its corners rounded as macOS's are
# (radius ~22.5% of the plate), the goat kept where it breaks out of it, then the plate set on Apple's grid (824 of 1024)
# with a soft shadow.
#
# Needs ImageMagick 7 (magick) and, on macOS, iconutil. Run from this folder: ./convert.sh
set -e
cd "$(dirname "$0")"

src=IconBase_Layers_1024x1024.png
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# The old plate (frame included) and the plate's look over a light background
left=28
right=996
radius=$(( (right - left) * 225 / 1000 ))

# The frame: green pixels near the edge (green code text inside the plate stays)
magick $src -fx "(g-r>0.15 && g-b>0.08 && a>0.3)?1:0" -alpha off \
    \( -size 1024x1024 xc:white -fill black -draw "rectangle 70,70 954,954" \) -compose multiply -composite \
    -morphology dilate disk:2 "$work/frame.png"

# The picture on an opaque plate; the frame painted in the plate's colour
magick -size 1024x1024 xc:none -fill "rgb(150,150,160)" -draw "rectangle $left,$left $right,$right" \
    $src -compose over -composite "$work/flat.png"
plate=$(magick "$work/flat.png" -format "%[pixel:p{500,975}]" info:)

# What stays: the new rounded plate, the goat (its light areas, grown to take in the outlines) and the goat outside
# the old plate (horn, fur, beard)
magick $src -background black -alpha remove -colorspace gray -threshold 85% \
    -define connected-components:area-threshold=3000 -define connected-components:mean-color=true \
    -connected-components 8 -threshold 50% -morphology dilate disk:10 "$work/goat.png"
magick $src -alpha extract "$work/alpha.png"
magick "$work/goat.png" -morphology dilate disk:12 "$work/goatwide.png"
magick "$work/alpha.png" \( -size 1024x1024 xc:white -fill black -draw "rectangle $left,$left $right,$right" \) \
    -compose multiply -composite "$work/goatwide.png" -compose multiply -composite "$work/outside.png"
magick -size 1024x1024 xc:black -fill white -draw "roundrectangle $left,$left $right,$right $radius,$radius" \
    \( "$work/goat.png" "$work/alpha.png" -compose multiply -composite \) \
    -compose lighten -composite "$work/outside.png" -compose lighten -composite -alpha off "$work/mask.png"

magick "$work/flat.png" \( -size 1024x1024 xc:"$plate" \) "$work/frame.png" -compose over -composite \
    -alpha off "$work/mask.png" -compose copyopacity -composite "$work/full.png"

# Apple's grid: the plate 824 of 1024, centred, a soft shadow below
scaled=$(( 1024 * 824 / (right - left) ))
magick "$work/full.png" -resize ${scaled}x${scaled} "$work/scaled.png"
magick -size 1024x1024 xc:none \
    \( "$work/scaled.png" -background black -shadow 45x14+0+10 \) -gravity center -geometry +0+10 -compose over -composite \
    "$work/scaled.png" -gravity center -compose over -composite GoatEdit_1024.png

# Linux (hicolor 512 + scalable), the window icon, Windows
magick GoatEdit_1024.png -resize 512x512 com.gnilk.goatedit.png
cp com.gnilk.goatedit.png ../Resources/appicon.png
{
    echo '<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="512" height="512" viewBox="0 0 512 512">'
    printf '<image width="512" height="512" xlink:href="data:image/png;base64,'
    base64 < com.gnilk.goatedit.png | tr -d '\n'
    echo '"/>'
    echo '</svg>'
} > com.gnilk.goatedit.svg
magick GoatEdit_1024.png -define icon:auto-resize=256,128,64,48,32,16 GoatEdit.ico

# macOS
if command -v iconutil >/dev/null 2>&1; then
    iconset="$work/GoatEdit.iconset"
    mkdir "$iconset"
    for size in 16 32 128 256 512; do
        magick GoatEdit_1024.png -resize ${size}x${size} "$iconset/icon_${size}x${size}.png"
        magick GoatEdit_1024.png -resize $((size * 2))x$((size * 2)) "$iconset/icon_${size}x${size}@2x.png"
    done
    iconutil -c icns "$iconset" -o ../CMake/GoatEdit.icns
fi
echo "Done: GoatEdit_1024.png, com.gnilk.goatedit.png/.svg, GoatEdit.ico, ../Resources/appicon.png, ../CMake/GoatEdit.icns"
