@echo off
rem Puts back everything WuYou has changed in Windows, and ends WuYou. Settings are kept.
start "" "%~dp0WuYou.exe" --restore
