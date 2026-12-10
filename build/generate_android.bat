@echo off
setlocal
set "XMAKE_CONFIGDIR=%~dp0android/arm64-v8a_28_Release"
if not defined ANDROID_NDK_ROOT (
  echo ANDROID_NDK_ROOT is required.
  exit /b 1
)
xmake f -P "%~dp0.." -c -o "build/android/arm64-v8a_28_Release" -p android -a arm64-v8a -m release --ndk="%ANDROID_NDK_ROOT%" --ndk_sdkver=28 --runtimes=c++_static --sinen_cpp_tests=n
exit /b %errorlevel%
