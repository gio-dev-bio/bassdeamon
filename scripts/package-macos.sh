#!/bin/bash
set -euo pipefail

if [[ $# != 2 ]]; then
    echo "Usage: bash scripts/package-macos.sh /path/to/BassDeamon.vst3 /path/to/BassDeamon.pkg" >&2
    exit 64
fi
bundle="${1%/}"
output="$2"
if [[ "${bundle##*/}" != BassDeamon.vst3 || ! -f "$bundle/Contents/Info.plist" ]]; then
    echo "BassDeamon.vst3 bundle required." >&2
    exit 65
fi
version="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$bundle/Contents/Info.plist")"
component_id=audio.guybiorg.bassdeamon.vst3
staging="$(mktemp -d "${TMPDIR:-/tmp}/bassdeamon-pkg.XXXXXXXX")"
trap 'rm -rf -- "$staging"' EXIT
mkdir -p "$staging/payload"
/usr/bin/ditto --norsrc --noextattr --noqtn "$bundle" "$staging/payload/BassDeamon.vst3"

cat > "$staging/components.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<array><dict>
    <key>RootRelativeBundlePath</key><string>BassDeamon.vst3</string>
    <key>BundleIsRelocatable</key><false/>
    <key>BundleIsVersionChecked</key><true/>
    <key>BundleHasStrictIdentifier</key><true/>
    <key>BundleOverwriteAction</key><string>upgrade</string>
</dict></array>
</plist>
PLIST

cat > "$staging/requirements.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>os</key><array><string>11.0</string></array>
    <key>arch</key><array><string>x86_64</string><string>arm64</string></array>
</dict>
</plist>
PLIST

/usr/bin/pkgbuild --root "$staging/payload" --component-plist "$staging/components.plist" \
    --identifier "$component_id" --version "$version" --ownership recommended \
    --install-location /Library/Audio/Plug-Ins/VST3 "$staging/BassDeamon.vst3.pkg"
/usr/bin/productbuild --synthesize --product "$staging/requirements.plist" \
    --package "$staging/BassDeamon.vst3.pkg" "$staging/distribution.xml"
/usr/bin/productbuild --distribution "$staging/distribution.xml" --package-path "$staging" \
    --identifier "$component_id.installer" --version "$version" "$output"
