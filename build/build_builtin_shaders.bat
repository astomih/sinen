@echo off
setlocal
where slangc.exe >nul 2>&1 || (echo slangc.exe is required on PATH. >&2 & exit /b 1)
where xxd.exe >nul 2>&1 || (echo xxd.exe is required on PATH. >&2 & exit /b 1)
pushd "%~dp0..\src\gpu\shader\default" || exit /b 1

for %%S in (shader shader_instance cubemap renderer_vertex renderer_skinned) do (
  call :compile %%S VSMain vert || goto failed
)
for %%S in (shader font rect_color cubemap renderer_pbr renderer_pbr_ibl renderer_npr) do (
  call :compile %%S FSMain frag || goto failed
)
call :compile renderer_gi CSMain comp || goto failed
popd
exit /b 0

:compile
set "output=%1.%3.spv"
slangc "%1.slang" -entry %2 -target spirv -profile spirv_1_4 -emit-spirv-directly -matrix-layout-row-major -o "%output%" || exit /b 1
xxd -i "%output%" "%output%.hpp"
exit /b %errorlevel%

:failed
popd
exit /b 1
