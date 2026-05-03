@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist tests\obj mkdir tests\obj
cl /nologo /std:c++17 /W3 /EHsc /Fotests\obj\ /c tests\loc_service_race_tester.cpp
if errorlevel 1 exit /b 1
link /out:tests\loc_service_race_tester.exe tests\obj\loc_service_race_tester.obj loc_agent.obj loc_arena.obj loc_builder.obj loc_index.obj loc_ipc.obj loc_manifest.obj loc_persist.obj loc_scanner.obj loc_service_runtime.obj loc_watcher.obj
exit /b %errorlevel%
