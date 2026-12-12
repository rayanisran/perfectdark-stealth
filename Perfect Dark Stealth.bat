@echo off
rem Perfect Dark Stealth (PC)
cd /d "%~dp0"
start "" build\pd.x86_64.exe --savedir ./data
