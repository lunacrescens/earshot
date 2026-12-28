#!/bin/sh
# Builds a universal, ad-hoc signed Earshot.dmg.
# Needs Node.js, and `npm ci` once in server/.
#   QT_DIR=/path/to/Qt/6.8.3/macos agent/packaging/macos.sh
set -eu
cd "$(dirname "$0")/.."
: "${QT_DIR:?Set QT_DIR to the Qt folder that contains bin/macdeployqt}"
BUILD=build-macos
APP="$BUILD/Earshot.app"

# The app carries the server, so never package an old one.
(cd ../server && npm run --silent bundle)

# Start from an empty bundle. CMake writes Info.plist while configuring, so
# this has to come first.
rm -rf "$APP"
cmake -G Ninja -S . -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$QT_DIR" \
  "-DCMAKE_OSX_ARCHITECTURES=x86_64;arm64" -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0
cmake --build "$BUILD"
ctest --test-dir "$BUILD" --output-on-failure -j 4

"$QT_DIR/bin/macdeployqt" "$APP"
# Signing comes last, because macdeployqt changes the files it copies.
codesign --force --deep --sign - "$APP"
codesign --verify --deep --strict "$APP"
codesign -dv "$APP" 2>&1 | grep -qx 'Identifier=app.earshot.Earshot' || {
  echo "The app has no valid Info.plist" >&2
  exit 1
}
for binary in "$APP/Contents/MacOS/Earshot" \
  "$APP/Contents/Frameworks/MediaRemoteAdapter.framework/MediaRemoteAdapter" \
  "$APP/Contents/Frameworks/QtCore.framework/QtCore"; do
  for arch in x86_64 arm64; do
    lipo "$binary" -verify_arch "$arch" || { echo "$binary lacks $arch" >&2; exit 1; }
  done
done

STAGE="$BUILD/dmg"
rm -rf "$STAGE" "$BUILD/Earshot.dmg"
mkdir "$STAGE"
ditto "$APP" "$STAGE/Earshot.app"
ln -s /Applications "$STAGE/Applications"
hdiutil create -quiet -volname Earshot -srcfolder "$STAGE" -format UDZO "$BUILD/Earshot.dmg"
echo "Created agent/$BUILD/Earshot.dmg"
