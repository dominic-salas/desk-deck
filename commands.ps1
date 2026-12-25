<#
Everything for setting up and running the desk deck. In this folder:

  .\deck setup          install what is needed and build the board's program
  .\deck flash [COM5]   put that program on the board
  .\deck start          run the PC program now and at every sign-in
  .\deck stop           stop it until the next  .\deck start
  .\deck restart        stop and start it, such as after changing config.toml
  .\deck check          say what config.toml means, or what is wrong in it
  .\deck log            show the last lines of the PC program's log
  .\deck test           run the tests of both programs and draw every screen
  .\deck remove         no longer run the PC program at sign-in
#>
param([string]$Command = 'help', [string]$Port = '', [string]$Board = 'E32R28T')

$ErrorActionPreference = 'Stop'
$pc = Join-Path $PSScriptRoot 'pc'
$firmware = Join-Path $PSScriptRoot 'firmware'
$pcPython = Join-Path $pc '.venv\Scripts\python.exe'
$firmwarePython = Join-Path $firmware '.venv\Scripts\python.exe'
$task = 'Desk deck companion'

function Invoke-Step([string]$Folder, [string]$Program, [string[]]$Arguments) {
    Push-Location $Folder
    try { & $Program @Arguments } finally { Pop-Location }
    if ($LASTEXITCODE) { throw "That did not work: $Program $Arguments" }
}

function Assert-Setup {
    if (-not ((Test-Path $pcPython) -and (Test-Path $firmwarePython))) {
        throw 'Run  .\deck setup  first.'
    }
}

function Test-Running {
    $found = Get-ScheduledTask -TaskName $task -ErrorAction SilentlyContinue
    return [bool]($found -and $found.State -eq 'Running')
}

function Stop-Companion {
    if (Get-ScheduledTask -TaskName $task -ErrorAction SilentlyContinue) {
        # Off as well, or its 5-minute check would bring it back.
        Disable-ScheduledTask -TaskName $task | Out-Null
        Stop-ScheduledTask -TaskName $task
        # The port is free only once the program has gone.
        for ($i = 0; $i -lt 20 -and (Test-Running); $i++) { Start-Sleep -Milliseconds 250 }
    }
}

function Resume-Companion {
    Enable-ScheduledTask -TaskName $task | Out-Null
    Start-ScheduledTask -TaskName $task
}

switch ($Command) {
    'setup' {
        if (-not (Get-Command uv -ErrorAction SilentlyContinue)) {
            throw "uv is missing. Run  winget install astral-sh.uv  then open a new terminal and try again."
        }
        $config = Join-Path $PSScriptRoot 'config.toml'
        if (-not (Test-Path $config)) {
            Copy-Item (Join-Path $PSScriptRoot 'config.example.toml') $config
        }
        Invoke-Step $pc 'uv' @('sync', '--frozen')
        if (-not (Test-Path $firmwarePython)) {
            Invoke-Step $firmware 'uv' @('venv', '--python', '3.13', '.venv')
        }
        Invoke-Step $firmware 'uv' @('pip', 'install', '--python', $firmwarePython, '-r', 'requirements.txt')
        Invoke-Step $firmware $firmwarePython @('tools/gen_assets.py')
        'Building the board program. The first time downloads about 2 GB and takes several minutes.'
        Invoke-Step $firmware $firmwarePython @('tools/pio.py', 'run', '-e', $Board)
        'Done. Plug the board in and run  .\deck flash'
    }
    'flash' {
        Assert-Setup
        $was = Test-Running
        Stop-Companion
        $arguments = @('tools/pio.py', 'run', '-e', $Board, '-t', 'upload')
        if ($Port) { $arguments += @('--upload-port', $Port) }
        try {
            Invoke-Step $firmware $firmwarePython @('tools/gen_assets.py')
            Invoke-Step $firmware $firmwarePython $arguments
        } finally {
            if ($was) { Resume-Companion }
        }
        if (-not $was) { 'Done. Now run  .\deck start' }
    }
    'start' {
        Assert-Setup
        & (Join-Path $pc 'install_autostart.ps1')
    }
    'stop' { Stop-Companion }
    'restart' {
        if (-not (Get-ScheduledTask -TaskName $task -ErrorAction SilentlyContinue)) {
            throw 'It is not set up to run yet. Use  .\deck start'
        }
        Stop-Companion
        Resume-Companion
    }
    'remove' { & (Join-Path $pc 'install_autostart.ps1') -Uninstall }
    'check' {
        Assert-Setup
        Invoke-Step $pc $pcPython @('app.py', '--check')
        if (Test-Running) { 'The PC program is running.' } else { 'The PC program is not running.' }
    }
    'log' {
        $log = Join-Path $PSScriptRoot 'data\companion.log'
        if (Test-Path $log) { Get-Content $log -Tail 40 } else { 'There is no log yet.' }
    }
    'test' {
        Assert-Setup
        Invoke-Step $pc $pcPython @('-m', 'pytest', '-q')
        Invoke-Step $firmware $firmwarePython @('tools/gen_assets.py')
        Invoke-Step $firmware $firmwarePython @('tools/host.py', 'all')
        'The screens are in firmware\screenshots.'
    }
    default { Get-Help $PSCommandPath | Out-Null; (Get-Content $PSCommandPath -TotalCount 13)[1..11] }
}
