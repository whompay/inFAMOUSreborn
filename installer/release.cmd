@echo off
rem Release build of the launcher and the installer, without the folder names of this PC inside the programs.
rem "infamous-installer package" refuses programs that still contain them.
cd /d "%~dp0"
if not defined CARGO_HOME set "CARGO_HOME=%USERPROFILE%\.cargo"
"%CARGO_HOME%\bin\cargo.exe" build --release --locked --config "build.rustflags=['--remap-path-prefix=%CARGO_HOME%=cargo','--remap-path-prefix=%CD%=installer']" %*
