@echo off
rem Link-only: relinks dilc.exe from the .obj files already in this folder (used
rem when another agent's half-made edit stops one source compiling, and the
rem previous .obj of that file is still good).
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
link /nologo /INCREMENTAL:NO /OUT:build\fix1019-rep\dilc.exe build\fix1019-rep\*.obj build\dilc-host\sqlite3.obj build\dilc-host\sqlite322.obj build\dilc-host\dilc_sqlite_bundled.obj
