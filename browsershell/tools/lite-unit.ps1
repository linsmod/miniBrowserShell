# tools/lite-unit.ps1 - unit tests for the lite shell's pure model (app_tabs.c).
#
# The lite shell (minishell2.exe) deliberately has no probe / --ui-shot / test
# hooks: its only tests are unit tests of the new model modules, run through
# `--unit`. No window, no engine, no desktop.
#
#   pwsh -File tools\lite-unit.ps1

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell2.exe'

if (-not (Test-Path $exe)) {
    throw "minishell2.exe not found: $exe (build the minishell2 target first)"
}

& $exe --unit

if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

exit 0
