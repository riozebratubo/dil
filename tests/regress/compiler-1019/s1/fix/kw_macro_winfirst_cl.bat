@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cl /nologo /std:c++17 /permissive- /EHsc /c /W3 /I. /Ibuild\fix1019-s1\probe /Fobuild\fix1019-s1\msvc\ tests\regress\compiler-1019\s1\fix\kw_macro_winfirst.cpp
