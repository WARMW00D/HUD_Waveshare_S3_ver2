@echo off
rem Build hud_sim.exe (HUD simulator for Windows).
rem Needs: git + a C compiler in PATH: zig (ziglang.org, one zip) or MinGW-w64 gcc.
rem LVGL 8.4.0 is cloned into .\lvgl on the first run; objects go to .\build.
setlocal enabledelayedexpansion
cd /d "%~dp0"

set "FW=../../HUD_Waveshare_S3_ver2"
rem Firmware folder: argument (remembered in fw_path.txt) > fw_path.txt > ..\..\HUD_Waveshare_S3_ver2
if not "%~1"=="" (
  set "FW=%~1"
  >fw_path.txt echo !FW!
) else if exist fw_path.txt (
  set /p FW=<fw_path.txt
)
set "FW=!FW:\=/!"
if "!FW:~-1!"=="/" set "FW=!FW:~0,-1!"
if not exist "!FW!/hud_mockup.c" (
  echo ERROR: firmware folder not found: !FW!
  exit /b 1
)
echo Firmware: !FW!
set "CC="
where zig >nul 2>nul && set "CC=zig cc -target x86_64-windows-gnu"
if not defined CC where gcc >nul 2>nul && set "CC=gcc"
if not defined CC (
  echo ERROR: neither zig nor gcc found in PATH
  exit /b 1
)
echo Compiler: %CC%

if not exist lvgl\lvgl.h (
  git clone --depth 1 -b v8.4.0 https://github.com/lvgl/lvgl.git lvgl || exit /b 1
)

set "CF=-O2 -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE -I. -Ishim -Ilvgl -I"!FW!""
if not exist build\lv mkdir build\lv

rem ---- LVGL: compiled once (delete .\build to rebuild) ----
if not exist build\lv.rsp (
  echo [1/3] LVGL, a few minutes...
  set N=0
  for /r lvgl\src %%f in (*.c) do (
    set /a N+=1
    %CC% %CF% -w -c "%%f" -o build\lv\!N!.o || exit /b 1
    echo build/lv/!N!.o>>build\lv.tmp
  )
  ren build\lv.tmp lv.rsp
)

rem ---- HUD firmware sources, unchanged ----
echo [2/3] HUD firmware sources...
set "OBJS="
rem Include all firmware fonts, including the startup screen.
for %%F in ("!FW!/psd_speedlimit.c" "!FW!/cam_alert.c" "!FW!/hud_images.c" "!FW!/hud_min_images.c" "!FW!/hud_nav_images.c" "!FW!/hud_nav_road.c" "!FW!/hud_sounds.c" "!FW!/hud_font_mcam.c" "!FW!/hud_font_mcdisc2.c" "!FW!/hud_font_mcdisc3.c" "!FW!/hud_font_mdist.c" "!FW!/hud_font_menu.c" "!FW!/hud_font_msign2.c" "!FW!/hud_font_msign3.c" "!FW!/hud_font_mspeed.c" "!FW!/hud_font_fullspeed.c" "!FW!/hud_font_mstreet.c" "!FW!/hud_font_munit20.c" "!FW!/hud_font_munit22.c" "!FW!/hud_font_splash.c" "!FW!/hud_font_splash_sub.c") do (
  %CC% %CF% -w -c "!FW!/%%~nxF" -o "build/%%~nF.o" || exit /b 1
  set "OBJS=!OBJS! build/%%~nF.o"
)

echo [3/3] simulator...
%CC% %CF% -w -c sim_mockup.c -o build\sim_mockup.o || exit /b 1
%CC% %CF% -w -c sim_decode_mlb.c -o build\sim_decode_mlb.o || exit /b 1
%CC% %CF% -w -c sim_decode_mqb.c -o build\sim_decode_mqb.o || exit /b 1
%CC% %CF% -Wall -c sim_core.c -o build\sim_core.o || exit /b 1
%CC% %CF% -Wall -c sim_win.c -o build\sim_win.o || exit /b 1
%CC% %CF% -Wall -c sim_map.c -o build\sim_map.o || exit /b 1
%CC% %CF% -Wall -c sim_video.c -o build\sim_video.o || exit /b 1
%CC% -o hud_sim.exe build/sim_video.o build/sim_win.o build/sim_map.o build/sim_core.o build/sim_decode_mlb.o build/sim_decode_mqb.o build/sim_mockup.o %OBJS% @build/lv.rsp -municode -mwindows -Wl,--subsystem,windows -lgdi32 -luser32 -lcomdlg32 -lcomctl32 -lshell32 -lole32 -lwinmm -lws2_32 -lgdiplus -lavifil32 -s || exit /b 1
echo OK: hud_sim.exe
