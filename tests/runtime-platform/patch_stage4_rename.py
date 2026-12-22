# v11 stage 4: the app is no longer an ImGui demo. Package com.example.dilmin,
# out\dilmin.apk, label "DIL Min", and build.ps1 without the two options that
# only ever configured ImGui (its embedded font and its key logging).

def patch(path, pairs):
    s = open(path, encoding='utf-8').read()
    for a, b in pairs:
        assert s.count(a) == 1, (path, a[:70])
        s = s.replace(a, b, 1)
    open(path, 'w', encoding='utf-8').write(s)

patch('build.ps1', [
    ("    Builds the minimal Dear ImGui Android APK without Gradle.",
     "    Builds the DIL demo APK without Gradle."),
    ("    -> zipalign -> apksigner. Produces out\\imguimin.apk.",
     "    -> zipalign -> apksigner. Produces out\\dilmin.apk."),
    ("    .\\build.ps1 -SystemFont:$false      # embed ProggyClean instead\n", ""),
    ("    [bool]   $SystemFont = $true,\n\n", ""),
    ("    # IME / key-event diagnostics to logcat under the tag \"imguimin\".\n"
     "    [bool]   $LogInput = $true,\n\n", ""),
    ("    \"-DUSE_SYSTEM_FONT=$(if ($SystemFont) {'ON'} else {'OFF'})\" `\n", ""),
    ("    \"-DLOG_INPUT=$(if ($LogInput) {'ON'} else {'OFF'})\" `\n", ""),
    ("$apk        = Join-Path $out 'imguimin.apk'", "$apk        = Join-Path $out 'dilmin.apk'"),
    ("am start -n com.example.imguimin/android.app.NativeActivity",
     "am start -n com.example.dilmin/android.app.NativeActivity"),
])

patch('AndroidManifest.xml', [
    ('package="com.example.imguimin"', 'package="com.example.dilmin"'),
    ("    <!-- GLES 3.0 is what imgui_impl_opengl3 is compiled against here. -->\n",
     "    <!-- GLES 3.0 is what DIL's renderer (dil/render/dil_gl.cpp) draws with. -->\n"),
    ('android:label="ImGui Min"', 'android:label="DIL Min"'),
])
print('ok')
