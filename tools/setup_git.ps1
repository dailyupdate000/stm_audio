# setup_git.ps1 -- one-time git setup for this repository (run from anywhere).
# setup_git.ps1 —— 本仓库的一次性 git 设置（可在任意目录运行）。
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
# * 如果还没有仓库，则创建仓库（分支 "main"）
# * 只修改仓库本地设置（不会改动你的全局 git 配置）：
#     core.autocrlf false   行尾由 .gitattributes 决定
#     core.safecrlf warn
#     commit.template       .gitmessage（格式：领域: 摘要）
#     pull.rebase true      保持线性历史
# * 显示将要提交的内容。它"不会"提交：先检查，然后运行上面的
#   git add -A 和 git commit 命令。
#
# Your name and e-mail must be set once per PC (if not already):
#     git config --global user.name  "Your Name"
#     git config --global user.email "you@example.com"
# 每台电脑需要设置一次你的姓名和电子邮件（如果尚未设置），命令见上。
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
