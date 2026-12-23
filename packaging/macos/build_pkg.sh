#!/bin/bash
# Builds the macOS installer (.pkg) from a folder containing OpenAM-PSS480 bundles (.vst3, .component, .clap, .app).
#   packaging/macos/build_pkg.sh <folder with the bundles> <output .pkg> [version]
#
# Installs system-wide (/Library/Audio/Plug-Ins/{VST3,Components,CLAP}, /Applications) or per-user (~/Library/..., ~/Applications).
# Based on the installer pattern from OpenAM-R2 / HYDRATE (Adrian Dantas).
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
src="$1"
out="$2"
version="${3:-}"
[ -n "$version" ] || [ ! -f "$root/VERSION" ] || version=$(tr -d ' \r\n' < "$root/VERSION")
[ -n "$version" ] || { echo "no version found" >&2; exit 1; }

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/pkgs" "$work/resources"

product="OpenAM-PSS480"
choices=""
refs=""

component() {
    local id="$1" bundle="$2" dest="$3" title="$4" desc="$5" name base pid
    name="$(basename "$bundle")"
    base="${name%.*}"
    pid="com.alanmarcero.openampss480.pkg.$id"

    mkdir -p "$work/root-$id" "$work/scripts-$id"
    ditto "$bundle" "$work/root-$id/$name"
    xattr -cr "$work/root-$id/$name"
    codesign --force --deep -s "${CODESIGN_IDENTITY:--}" "$work/root-$id/$name"

    cat > "$work/scripts-$id/preinstall" <<EOF
#!/bin/sh
[ -n "\$2" ] && [ -d "\$2/$name" ] && rm -rf "\$2/$name"
exit 0
EOF
    if [ "$id" = au ]; then
        printf '#!/bin/sh\nkillall -9 AudioComponentRegistrar 2>/dev/null\nexit 0\n' > "$work/scripts-$id/postinstall"
    fi
    chmod +x "$work/scripts-$id"/*

    pkgbuild --analyze --root "$work/root-$id" "$work/$id.plist" >/dev/null
    plutil -replace 0.BundleIsRelocatable -bool NO "$work/$id.plist"

    pkgbuild --quiet --root "$work/root-$id" --component-plist "$work/$id.plist" \
        --identifier "$pid" --version "$version" \
        --install-location "$dest" --scripts "$work/scripts-$id" "$work/pkgs/$id.pkg"

    choices="$choices    <line choice=\"$id\"/>
"
    refs="$refs    <choice id=\"$id\" title=\"$title\" description=\"$desc\">
        <pkg-ref id=\"$pid\"/>
    </choice>
    <pkg-ref id=\"$pid\" version=\"$version\" onConclusion=\"none\">$id.pkg</pkg-ref>
"
}

shopt -s nullglob
n=0
for b in "$src"/*.vst3; do
    component vst3 "$b" /Library/Audio/Plug-Ins/VST3 "VST3 plugin" \
        "$(basename "$b"), for Ableton Live, Cubase, Bitwig, Reaper, FL Studio and other VST3 hosts."
    n=$((n + 1))
done
for b in "$src"/*.component; do
    component au "$b" /Library/Audio/Plug-Ins/Components "Audio Unit" \
        "$(basename "$b"), for Logic Pro, GarageBand, MainStage and other AU hosts."
    n=$((n + 1))
done
for b in "$src"/*.clap; do
    component clap "$b" /Library/Audio/Plug-Ins/CLAP "CLAP plugin" \
        "$(basename "$b"), for Bitwig Studio, Reaper, FL Studio and other CLAP hosts."
    n=$((n + 1))
done
for b in "$src"/*.app; do
    component app "$b" /Applications "Standalone App" "$(basename "$b"), runs on its own without a DAW."
    n=$((n + 1))
done
[ "$n" -gt 0 ] || { echo "no .vst3, .component, .clap or .app in $src" >&2; exit 1; }

cat > "$work/resources/welcome.html" <<EOF
<!DOCTYPE html>
<html><head><meta charset="utf-8"></head>
<body style="font-family: -apple-system, Helvetica, sans-serif; font-size: 13px;">
<h2>$product $version</h2>
<p>This installs $product by Alan Marcero. Under <b>Customize</b> you can choose which formats to install.</p>
<p>Includes 100 pre-bundled Alan M Bank A FM voices, plus BYOR hardware ROM loading.</p>
<p>An older version is replaced cleanly. Your own patches and settings are kept.</p>
</body></html>
EOF

cat > "$work/resources/conclusion.html" <<EOF
<!DOCTYPE html>
<html><head><meta charset="utf-8"></head>
<body style="font-family: -apple-system, Helvetica, sans-serif; font-size: 13px;">
<h2>$product is installed</h2>
<p>Restart your DAW or rescan plugins to load $product. Questions or bug reports: github.com/alanmarcero/OpenAM-PSS480.</p>
</body></html>
EOF

license=""
if [ -f "$root/LICENSE" ]; then
    {
        cat "$root/LICENSE"
        printf '\n\n--- Pre-Bundled Open-Web Presets Notice ---\n\n'
        [ -f "$root/presets/README.md" ] && cat "$root/presets/README.md"
        for ofl in "$root"/fonts/OFL-*.txt; do
            [ -f "$ofl" ] || continue
            printf '\n\n--- %s ---\n\n' "$(basename "$ofl")"
            cat "$ofl"
        done
    } > "$work/resources/LICENSE.txt"
    license='    <license file="LICENSE.txt" mime-type="text/plain"/>'
fi

cat > "$work/distribution.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>$product $version</title>
    <organization>com.alanmarcero</organization>
    <welcome file="welcome.html" mime-type="text/html"/>
$license
    <conclusion file="conclusion.html" mime-type="text/html"/>
    <options customize="allow" require-scripts="false" hostArchitectures="arm64,x86_64"/>
    <domains enable_anywhere="false" enable_currentUserHome="true" enable_localSystem="true"/>
    <volume-check>
        <allowed-os-versions>
            <os-version min="11.0"/>
        </allowed-os-versions>
    </volume-check>
    <choices-outline>
$choices    </choices-outline>
$refs</installer-gui-script>
EOF

sign=()
[ -n "${INSTALLER_IDENTITY:-}" ] && sign=(--sign "$INSTALLER_IDENTITY")
productbuild --distribution "$work/distribution.xml" --package-path "$work/pkgs" \
    --resources "$work/resources" --version "$version" ${sign[@]+"${sign[@]}"} "$out"
pkgutil --payload-files "$out" | /usr/bin/grep -E '\.(vst3|component|clap|app)$' || true
echo "$out ($product $version)"
