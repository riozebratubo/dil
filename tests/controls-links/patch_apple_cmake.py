"""On Apple: URL types, entitlements and the iOS share
extension into dil_ios.cmake / dil_macos.cmake, the iOS host's link and share
entry points, and the extension's signing in tools/ios/build-ios.sh. Kept as
the record of the edit; run once from the repo root. Built on the next Mac
build (none here)."""
import sys

def patch(path, pairs):
    s = open(path, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for a, b in pairs:
        a = a.replace('\n', nl)
        b = b.replace('\n', nl)
        if s.count(a) != 1:
            sys.exit(f'{path}: {s.count(a)} matches for {a[:70]!r}')
        s = s.replace(a, b)
    open(path, 'w', encoding='utf-8', newline='').write(s)

patch('dil/cmake/dil_ios.cmake', [
('''    string(APPEND _p "</dict>\\n</plist>\\n")
    set(${out} "${_p}" PARENT_SCOPE)
endfunction()

# The privacy manifest''', '''    # dil_app(... LINKS / SHARE_IN): the schemes, and the share extension's (dil_inbound.cmake).
    dil_inbound_apple_url_types(_url_types "${DILIOS_ID}" TRUE)
    string(APPEND _p "${_url_types}")
    string(APPEND _p "</dict>\\n</plist>\\n")
    set(${out} "${_p}" PARENT_SCOPE)
endfunction()

# The privacy manifest'''),
('''    string(APPEND _e "\\t<key>get-task-allow</key>\\n\\t<true/>\\n")
    string(APPEND _e "</dict>\\n</plist>\\n")''', '''    string(APPEND _e "\\t<key>get-task-allow</key>\\n\\t<true/>\\n")
    # Universal Links' associated domains and the share extension's app group (dil_inbound.cmake).
    dil_inbound_ios_entitlements(_inbound_ent "${DILIOS_ID}")
    string(APPEND _e "${_inbound_ent}")
    string(APPEND _e "</dict>\\n</plist>\\n")'''),
('''    set_source_files_properties(${_icons} "${_gen}/PrivacyInfo.xcprivacy" "${_pak}" PROPERTIES MACOSX_PACKAGE_LOCATION "")''',
'''    set_source_files_properties(${_icons} "${_gen}/PrivacyInfo.xcprivacy" "${_pak}" PROPERTIES MACOSX_PACKAGE_LOCATION "")
    # SHARE_IN: Share.appex in PlugIns (dil_inbound.cmake).
    dil_inbound_ios_share_extension(${_target} "${DILIOS_ID}" "${DILIOS_NAME}" "${ARG_VERSION_NAME}" "${ARG_VERSION_CODE}")'''),
])

patch('dil/cmake/dil_macos.cmake', [
('''    string(APPEND _p "</dict>\\n</plist>\\n")''', '''    # dil_app(... LINKS): the schemes `open myapp:...` reaches the app by (dil_inbound.cmake).
    dil_inbound_apple_url_types(_url_types "${DILMAC_ID}" FALSE)
    string(APPEND _p "${_url_types}")
    string(APPEND _p "</dict>\\n</plist>\\n")'''),
])

patch('tools/ios/build-ios.sh', [
('''# Signing: everything inside first, then the bundle. The simulator takes ad hoc; a device needs an identity and the
# provisioning profile (embedded), and is signed with the entitlements the profile grants.
if [ "$sdk" = device ] && [ -n "$sign" ]; then''', '''# Signing: everything inside first, then the bundle. The simulator takes ad hoc; a device needs an identity and the
# provisioning profile (embedded), and is signed with the entitlements the profile grants.
#
# SHARE_IN's Share.appex (dil_inbound.cmake) is signed first: on a device with its own profile (--share-profile, for
# <bundle id>.share, granting the app group); without one it is taken out, so the app still installs.
appex="$dest/PlugIns/Share.appex"
if [ -d "$appex" ]; then
    if [ "$sdk" = device ] && [ -n "$sign" ]; then
        if [ -n "$share_profile" ]; then
            cp "$share_profile" "$appex/embedded.mobileprovision"
            security cms -D -i "$share_profile" > "$build/gen/share/profile.plist"
            plutil -extract Entitlements xml1 -o "$build/gen/share/device-entitlements.plist" "$build/gen/share/profile.plist"
            codesign --force --sign "$sign" --entitlements "$build/gen/share/device-entitlements.plist" "$appex"
        else
            echo "build-ios: no --share-profile: the share extension is left out" >&2
            rm -rf "$appex"
        fi
    else
        codesign --force --sign - --entitlements "$build/gen/share/entitlements.plist" "$appex"
    fi
fi
if [ "$sdk" = device ] && [ -n "$sign" ]; then'''),
('''    for f in "$dest"/Frameworks/*.framework; do [ -e "$f" ] && codesign --force --sign - "$f"; done
    codesign --force --sign - "$dest"''', '''    for f in "$dest"/Frameworks/*.framework; do [ -e "$f" ] && codesign --force --sign - "$f"; done
    # The simulator honours entitlements in an ad hoc signature: the app group and associated domains.
    codesign --force --sign - --entitlements "$build/gen/entitlements.plist" "$dest"'''),
])
print('patched')
