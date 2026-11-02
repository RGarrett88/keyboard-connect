param(
    [string]$Config = 'kanata.kbd',
    [string]$SdkPath = $env:PICO_SDK_PATH
)
$ErrorActionPreference = 'Stop'
$taskRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'Invoke-KeyboardTool.ps1')
$taskConfig = if ([IO.Path]::IsPathRooted($Config)) { $Config } else { Join-Path $taskRoot $Config }
$taskConfig = (Resolve-Path -LiteralPath $taskConfig).Path
if (!$SdkPath) { $SdkPath = Join-Path $taskRoot 'build/pico-sdk' }
$SdkPath = (Resolve-Path -LiteralPath $SdkPath).Path

# Prefer installed tools; the existing workspace's portable tools also work.
foreach ($taskDir in @('build/tools/w64devkit/bin', 'build/tools/bin', 'build/tools',
        'build/tools/cmake-3.31.5-windows-x86_64/bin', 'build/cargo/bin')) {
    $taskFull = Join-Path $taskRoot $taskDir
    if (Test-Path -LiteralPath $taskFull) { $env:PATH = $taskFull + ';' + $env:PATH }
}
if (Test-Path -LiteralPath (Join-Path $taskRoot 'build/rustup/settings.toml')) {
    $env:RUSTUP_HOME = Join-Path $taskRoot 'build/rustup'
    $env:CARGO_HOME = Join-Path $taskRoot 'build/cargo'
}
$taskCmake = (Get-Command cmake -ErrorAction Stop).Source
$taskNinja = (Get-Command ninja -ErrorAction Stop).Source
$taskPython = Get-Command python, python3 -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source
if (!$taskPython) {
    $taskCache = Join-Path $taskRoot 'build/pico2w-config/CMakeCache.txt'
    if (Test-Path -LiteralPath $taskCache) {
        $taskMatch = Select-String -LiteralPath $taskCache -Pattern '^Python3_EXECUTABLE:[^=]+=(.+)$' | Select-Object -First 1
        if ($taskMatch) { $taskPython = $taskMatch.Matches[0].Groups[1].Value }
    }
}
if (!$taskPython -or !(Test-Path -LiteralPath $taskPython)) { throw 'Python 3 must be on PATH.' }
Get-Command cargo, rustup, arm-none-eabi-gcc -ErrorAction Stop | Out-Null
$taskTargets = Invoke-KeyboardTool rustup @('target', 'list', '--installed')
if (!($taskTargets -contains 'thumbv8m.main-none-eabi')) {
    throw 'Install the Rust Pico target first: rustup target add thumbv8m.main-none-eabi'
}

foreach ($taskVariant in @('config', 'keyboard-only')) {
    $taskBuild = Join-Path $taskRoot "build/pico2w-kanata-$taskVariant"
    $taskArgs = @('-S', (Join-Path $taskRoot 'firmware/pico_keyboard_adapter'), '-B', $taskBuild,
        '-G', 'Ninja', '-DPICO_BOARD=pico2_w', '-DCMAKE_BUILD_TYPE=Release',
        "-DCMAKE_MAKE_PROGRAM=$taskNinja", "-DPython3_EXECUTABLE=$taskPython", "-DPICO_SDK_PATH=$SdkPath",
        "-DKEYBOARD_ADAPTER_KANATA_CONFIG=$taskConfig", "-DKEYBOARD_ADAPTER_KEYBOARD_ONLY=$($taskVariant -eq 'keyboard-only')")
    foreach ($taskTool in @(@('picotool_DIR', 'build/tools/picotool/picotool'), @('pioasm_DIR', 'build/tools/sdk-tools/pioasm'))) {
        $taskToolPath = Join-Path $taskRoot $taskTool[1]
        if (Test-Path -LiteralPath $taskToolPath) { $taskArgs += "-D$($taskTool[0])=$taskToolPath" }
    }
    Invoke-KeyboardTool $taskCmake $taskArgs
    Invoke-KeyboardTool $taskCmake @('--build', $taskBuild, '--parallel', '8')
    $taskImage = Join-Path $taskBuild 'pico_keyboard_adapter.uf2'
    $taskVerify = @((Join-Path $taskRoot 'tests/verify_pico_usb.py'), $taskImage)
    if ($taskVariant -eq 'keyboard-only') { $taskVerify += '--keyboard-only' }
    if (Select-String -LiteralPath (Join-Path $taskBuild 'kanata-config.h') -Pattern '^#define KEYBOARD_ADAPTER_HAS_MOUSE 1$' -Quiet) {
        $taskVerify += '--mouse'
    }
    Invoke-KeyboardTool $taskPython $taskVerify
    $taskOutput = Join-Path $taskRoot "build/pico2w-1.2-kanata-$taskVariant.uf2"
    Copy-Item -LiteralPath $taskImage -Destination $taskOutput
    Write-Host "Ready to flash: $taskOutput"
}
