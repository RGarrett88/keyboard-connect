$ErrorActionPreference = 'Stop'
$taskRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'Invoke-KeyboardTool.ps1')
foreach ($taskDir in @('build/tools/w64devkit/bin', 'build/cargo/bin')) {
    $taskFull = Join-Path $taskRoot $taskDir
    if (Test-Path -LiteralPath $taskFull) { $env:PATH = $taskFull + ';' + $env:PATH }
}
if (Test-Path -LiteralPath (Join-Path $taskRoot 'build/rustup/settings.toml')) {
    $env:RUSTUP_HOME = Join-Path $taskRoot 'build/rustup'
    $env:CARGO_HOME = Join-Path $taskRoot 'build/cargo'
}
$env:CARGO_TARGET_X86_64_PC_WINDOWS_GNU_RUSTFLAGS = '-C link-self-contained=yes'
$env:CARGO_TARGET_DIR = Join-Path $taskRoot 'build/kanata-host'
$taskCompilerManifest = Join-Path $taskRoot 'config/kanata-compiler/Cargo.toml'
Invoke-KeyboardTool cargo @('test', '--locked', '--manifest-path', $taskCompilerManifest)
Invoke-KeyboardTool cargo @('build', '--locked', '--manifest-path', $taskCompilerManifest)
$taskCompiler = Join-Path $env:CARGO_TARGET_DIR 'debug/keyboard-connect-config.exe'
$taskRuntime = Join-Path $taskRoot 'firmware/kanata-runtime/Cargo.toml'
$env:CARGO_TARGET_DIR = Join-Path $taskRoot 'build/kanata-runtime'
foreach ($taskFixture in @('current-keyboard', 'future-actions')) {
    $taskGenerated = Join-Path $taskRoot "build/kanata-test-$taskFixture.rs"
    Invoke-KeyboardTool $taskCompiler @((Join-Path $taskRoot "tests/configs/$taskFixture.kbd"), $taskGenerated)
    $env:KEYBOARD_CONNECT_CONFIG_RS = $taskGenerated
    if ($taskFixture -eq 'current-keyboard') { Invoke-KeyboardTool cargo @('test', '--locked', '--manifest-path', $taskRuntime, '--lib') }
    else { Invoke-KeyboardTool cargo @('check', '--locked', '--manifest-path', $taskRuntime) }
}
$env:CARGO_TARGET_DIR = Join-Path $taskRoot 'build/kanata-upstream-tests'
Invoke-KeyboardTool cargo @('test', '--locked', '--manifest-path', (Join-Path $taskRoot 'third_party/kanata/keyberon/Cargo.toml'), '--lib')
