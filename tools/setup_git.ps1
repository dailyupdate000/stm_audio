# setup_git.ps1 -- one-time git setup for this repository (run from anywhere).
#
#   powershell -ExecutionPolicy Bypass -File tools\setup_git.ps1
#
# * creates the repository (branch "main") if there is none yet
# * repository-local settings only (your global git config is not touched):
#     core.autocrlf false   line endings come from .gitattributes instead
#     core.safecrlf warn
#     commit.template       .gitmessage (area: summary)
#     pull.rebase true      linear history
# * shows what would be committed. It does NOT commit: review, then run
#     git add -A
#     git commit -m "Initial import: Audio Buddy firmware, hardware and docs"
#
# Your name and e-mail must be set once per PC (if not already):
#     git config --global user.name  "Your Name"
#     git config --global user.email "you@example.com"
$ErrorActionPreference = 'Stop'
$root = Resolve-Path "$PSScriptRoot\.."
Set-Location $root
if (-not (Get-Command git -ErrorAction SilentlyContinue)) { throw 'git is not installed (https://git-scm.com/download/win)' }

if (-not (Test-Path (Join-Path $root '.git'))) {
    git init -b main | Out-Host
}
git config core.autocrlf false
git config core.safecrlf warn
git config commit.template .gitmessage
git config pull.rebase true

$name = git config user.name
if (-not $name) { Write-Host "Note: set your name/e-mail first: git config --global user.name ... / user.email ..." -ForegroundColor Yellow }

Write-Host "`nRepository ready in $root"
git status --short | Measure-Object | ForEach-Object { Write-Host "$($_.Count) files/folders to add. Review with: git status" }
