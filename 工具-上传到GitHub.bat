@echo off
REM ============================================================
REM  Atrium 3.2.0 - one-click push to GitHub
REM  Usage:
REM    1) Create an EMPTY repo on github.com named: atrium-desktop
REM       (do NOT tick README / License / .gitignore - keep it empty)
REM    2) Generate a Personal Access Token (classic) with "repo" scope:
REM       GitHub avatar -> Settings -> Developer settings -> Personal access tokens -> Tokens (classic) -> Generate new token
REM    3) Run this file. It asks for USERNAME, TOKEN and REPO NAME.
REM ============================================================
setlocal
cd /d "%~dp0"

set /p GH_USER="GitHub username: "
set /p GH_TOKEN="Personal Access Token (repo scope): "
set /p GH_REPO="Repository name [atrium-desktop]: "
if "%GH_REPO%"=="" set GH_REPO=atrium-desktop

echo.
echo [*] Configuring remote...
git remote set-url origin "https://%GH_USER%:%GH_TOKEN%@github.com/%GH_USER%/%GH_REPO%.git"
if errorlevel 1 goto :fail

echo [*] Pushing code and tag v3.2.0...
git push -u origin master --tags
if errorlevel 1 goto :fail

echo [*] Removing token from remote URL...
git remote set-url origin "https://github.com/%GH_USER%/%GH_REPO%.git"

echo.
echo [OK] Uploaded. Repo: https://github.com/%GH_USER%/%GH_REPO%
echo Remember to attach the installer to a Release:
echo   https://github.com/%GH_USER%/%GH_REPO%/releases/new
echo   Tag: v3.2.0
echo   Asset: Atrium-Setup-3.2.0-win-x64.exe
goto :end

:fail
echo.
echo [FAILED] Check: repo exists and is empty, token has repo scope, username is correct.
echo Restore the clean remote with:
echo   git remote set-url origin "https://github.com/%GH_USER%/%GH_REPO%.git"

:end
echo.
pause
