# Windows PowerShell 5.1 / Playnite script extension.
$script:Root = Join-Path $env:LOCALAPPDATA 'LiteStreamNX'
function Write-LiteJson($Path, $Object) {
    $dir = Split-Path -Parent $Path
    [IO.Directory]::CreateDirectory($dir) | Out-Null
    $temp = "$Path.$([guid]::NewGuid().ToString('N')).tmp"
    try {
        $json = ConvertTo-Json -InputObject $Object -Depth 6
        [IO.File]::WriteAllText($temp, $json, (New-Object System.Text.UTF8Encoding($false)))
        if ([IO.File]::Exists($Path)) {
            [IO.File]::Replace($temp, $Path, $null)
        } else {
            [IO.File]::Move($temp, $Path)
        }
    } finally {
        if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp -Force }
    }
}

function Export-LiteCatalog {
    $coverDir = Join-Path $script:Root 'covers'
    [IO.Directory]::CreateDirectory($coverDir) | Out-Null
    Add-Type -AssemblyName System.Drawing
    $games = @(
        foreach ($game in $PlayniteApi.Database.Games) {
            if (-not $game.IsInstalled -or $game.Hidden) { continue }
            $cover = $null
            if ($game.CoverImage) {
                try {
                    $source = $PlayniteApi.Database.GetFullFilePath($game.CoverImage)
                    if (Test-Path -LiteralPath $source) {
                        $dest = Join-Path $coverDir ($game.Id.ToString() + '.png')
                        if (-not (Test-Path -LiteralPath $dest) -or (Get-Item $source).LastWriteTimeUtc -gt (Get-Item $dest).LastWriteTimeUtc) {
                            $image = [Drawing.Image]::FromFile($source)
                            try {
                                $tmp = "$dest.$([guid]::NewGuid().ToString('N')).tmp"
                                try {
                                    $image.Save($tmp, [Drawing.Imaging.ImageFormat]::Png)
                                    if (Test-Path -LiteralPath $dest) { [IO.File]::Replace($tmp,$dest,$null) }
                                    else { [IO.File]::Move($tmp,$dest) }
                                } finally { if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Force } }
                            } finally { $image.Dispose() }
                        }
                        $cover = $dest
                    }
                } catch { $cover = $null }
            }
            @{id = $game.Id.ToString(); name = $game.Name; cover = $cover}
        }
    )
    Write-LiteJson (Join-Path $script:Root 'catalog.json') $games
}

function Write-LiteState($Game, [string]$Phase, $PidValue = $null, [bool]$Manual = $false) {
    $statePath = Join-Path (Join-Path $script:Root 'state') ($Game.Id.ToString() + '.json')
    if (($Phase -eq 'stopped' -or $Phase -eq 'cancelled') -and (Test-Path -LiteralPath $statePath)) {
        try {
            $old = Get-Content -LiteralPath $statePath -Raw | ConvertFrom-Json
            if ($old.pid) { $PidValue = $old.pid }
        } catch { $Manual = $true }
    }
    Write-LiteJson $statePath @{
        gameId = $Game.Id.ToString()
        phase = $Phase
        unixMs = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
        pid = $PidValue
        manual = $Manual
    }
}

function OnApplicationStarted { Export-LiteCatalog }
function OnLibraryUpdated { Export-LiteCatalog }

function OnGameStarting {
    param($eventArgs)
    # Refuse a different Playnite game if a LiteStream session is outstanding.
    $leasePath = Join-Path $script:Root 'active.json'
    if (Test-Path -LiteralPath $leasePath) {
        try {
            $lease = Get-Content -LiteralPath $leasePath -Raw | ConvertFrom-Json
            if ($lease.gameId -ne $eventArgs.Game.Id.ToString()) {
                $eventArgs.CancelStartup = $true
                return
            }
        } catch {
            $eventArgs.CancelStartup = $true
            return
        }
    }
    Write-LiteState $eventArgs.Game 'starting'
}
function OnGameStarted {
    param($eventArgs)
    $gamePid = $null
    if ($eventArgs.PSObject.Properties['StartedProcessId'] -and $eventArgs.StartedProcessId -gt 0) {
        $gamePid = [int]$eventArgs.StartedProcessId
    }
    Write-LiteState $eventArgs.Game 'running' $gamePid
}
function OnGameStopped {
    param($eventArgs)
    Write-LiteState $eventArgs.Game 'stopped' $null ([bool]$eventArgs.ManuallyStopped)
}
function OnGameStartupCancelled {
    param($eventArgs)
    Write-LiteState $eventArgs.Game 'cancelled'
}
Export-ModuleMember -Function OnApplicationStarted,OnLibraryUpdated,OnGameStarting,OnGameStarted,OnGameStopped,OnGameStartupCancelled
