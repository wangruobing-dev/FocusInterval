[CmdletBinding()]
param(
    [string]$LegacyProfile = (Join-Path $env:APPDATA 'time-management'),
    [string]$ElectronExecutable = 'C:\software\Time Management\Time Management.exe',
    [string]$Destination = (Join-Path $env:LOCALAPPDATA 'FocusInterval')
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$encoding = [Text.UTF8Encoding]::new($false)
$Destination = [IO.Path]::GetFullPath($Destination)
$legacyDatabase = Join-Path $LegacyProfile 'Local Storage\leveldb'
$executable = Get-Item -LiteralPath $ElectronExecutable
if (!(Test-Path -LiteralPath $legacyDatabase -PathType Container)) {
    throw "The old Local Storage database was not found: $legacyDatabase"
}

function Get-SnapshotSignature {
    param([string]$Directory)
    (Get-ChildItem -LiteralPath $Directory -File |
        Where-Object Name -ne 'LOCK' | Sort-Object Name |
        ForEach-Object { "$($_.Name)|$($_.Length)|$($_.LastWriteTimeUtc.Ticks)" }) -join "`n"
}

function Copy-LegacyDatabase {
    param([string]$Source, [string]$Target)

    [IO.Directory]::CreateDirectory($Target) | Out-Null
    $before = Get-SnapshotSignature $Source
    foreach ($file in Get-ChildItem -LiteralPath $Source -File | Where-Object Name -ne 'LOCK') {
        $reader = [IO.File]::Open($file.FullName, [IO.FileMode]::Open, [IO.FileAccess]::Read,
            ([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
        try {
            $writer = [IO.File]::Create((Join-Path $Target $file.Name))
            try {
                $reader.CopyTo($writer)
            } finally {
                $writer.Dispose()
            }
        } finally {
            $reader.Dispose()
        }
    }
    if ($before -cne (Get-SnapshotSignature $Source)) {
        throw 'The old settings changed while copying. Close Time Management and retry.'
    }
}

function Read-LegacyValue {
    param($Object, [string]$Name, [int]$Minimum, [int]$Maximum, [int]$Default)
    $field = $Object.PSObject.Properties[$Name]
    if ($null -eq $field -or $null -eq $field.Value) {
        return $Default
    }
    $number = 0
    if (![int]::TryParse([string]$field.Value, [ref]$number) -or
        $number -lt $Minimum -or $number -gt $Maximum) {
        return $Default
    }
    $number
}

function Read-LegacyImage {
    param([string]$Data)
    if ($Data -notmatch '^data:image/[-+.\w]+;base64,(?<data>[A-Za-z0-9+/=\r\n]+)$') {
        throw 'The legacy image is not in the expected format.'
    }
    $bytes = [Convert]::FromBase64String($Matches.data)
    Add-Type -AssemblyName PresentationCore
    $stream = [IO.MemoryStream]::new($bytes)
    try {
        $decoder = [Windows.Media.Imaging.BitmapDecoder]::Create($stream,
            [Windows.Media.Imaging.BitmapCreateOptions]::PreservePixelFormat,
            [Windows.Media.Imaging.BitmapCacheOption]::OnLoad)
        if ($decoder.Frames.Count -lt 1 -or $decoder.Frames[0].PixelWidth -lt 1) {
            throw 'The legacy image could not be decoded.'
        }
    } finally {
        $stream.Dispose()
    }
    return ,$bytes
}

$work = Join-Path ([IO.Path]::GetTempPath()) ('FocusInterval-import-' + [Guid]::NewGuid().ToString('N'))
$oldProfileCopy = Join-Path $work 'profile'
$runtime = Join-Path $work 'runtime'
$helper = Join-Path $runtime 'resources\app'
$result = Join-Path $work 'legacy.json'
$destinationSettings = Join-Path $Destination 'settings.ini'
$newImage = $null
$pendingSettings = $null
$committed = $false
$backup = $null

try {
    [IO.Directory]::CreateDirectory($Destination) | Out-Null
    if ([IO.File]::Exists($destinationSettings)) {
        $stamp = [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff')
        $backup = Join-Path $Destination "settings.before-migration-$stamp.ini"
        [IO.File]::Copy($destinationSettings, $backup, $false)
    }
    Copy-LegacyDatabase $legacyDatabase (Join-Path $oldProfileCopy 'Local Storage\leveldb')

    [IO.Directory]::CreateDirectory($helper) | Out-Null
    $runtimeFiles = Get-ChildItem -LiteralPath $executable.DirectoryName -File |
        Where-Object { $_.Extension -in '.dll', '.pak', '.dat', '.bin', '.json' }
    foreach ($file in $runtimeFiles) {
        Copy-Item -LiteralPath $file.FullName -Destination $runtime
    }
    $localeSource = Join-Path $executable.DirectoryName 'locales'
    if (Test-Path -LiteralPath $localeSource -PathType Container) {
        Copy-Item -LiteralPath $localeSource -Destination $runtime -Recurse
    }
    $copiedExecutable = Join-Path $runtime 'electron.exe'
    Copy-Item -LiteralPath $executable.FullName -Destination $copiedExecutable
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'read-legacy-profile.cjs') -Destination $helper
    [IO.File]::WriteAllText((Join-Path $helper 'package.json'),
        '{"name":"focusinterval-settings-import","main":"read-legacy-profile.cjs"}', $encoding)
    [IO.File]::WriteAllText((Join-Path $helper 'blank.html'),
        '<!doctype html><meta charset="utf-8"><title>Settings import</title>', $encoding)
    $start = [Diagnostics.ProcessStartInfo]::new()
    $start.FileName = $copiedExecutable
    $start.WorkingDirectory = $runtime
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.WindowStyle = [Diagnostics.ProcessWindowStyle]::Hidden
    $start.EnvironmentVariables['FOCUSINTERVAL_LEGACY_COPY'] = $oldProfileCopy
    $start.EnvironmentVariables['FOCUSINTERVAL_LEGACY_RESULT'] = $result

    $process = [Diagnostics.Process]::Start($start)
    try {
        if (!$process.WaitForExit(45000)) {
            $process.Kill()
            $process.WaitForExit()
            throw 'Reading the legacy settings timed out.'
        }
        if ($process.ExitCode -eq 2) {
            throw 'The old profile contains no saved Time Management settings.'
        }
        if ($process.ExitCode -ne 0 -or ![IO.File]::Exists($result)) {
            throw "The old runtime could not read the profile (exit $($process.ExitCode))."
        }
    } finally {
        $process.Dispose()
    }
    $old = ConvertFrom-Json -InputObject ([IO.File]::ReadAllText($result, $encoding))
    if ($null -eq $old -or $old -isnot [PSCustomObject]) {
        throw 'The old settings were not a JSON object.'
    }

    $eyeMin = Read-LegacyValue $old eyeRestMin 1 60 5
    $eyeMax = Read-LegacyValue $old eyeRestMax 1 60 10
    if ($eyeMin -ge $eyeMax) {
        $eyeMin, $eyeMax = 5, 10
    }
    $breakMinutes = Read-LegacyValue $old breakTime 1 600 50
    $restSeconds = Read-LegacyValue $old restDuration 1 3600 10
    $idleMinutes = Read-LegacyValue $old autoStopTime 30 1440 120
    $opacity = 70
    $opacityProperty = $old.PSObject.Properties['timerOpacity']
    if ($null -ne $opacityProperty -and $null -ne $opacityProperty.Value) {
        $oldOpacity = 0.0
        if ([double]::TryParse([string]$opacityProperty.Value, [Globalization.NumberStyles]::Float,
                [Globalization.CultureInfo]::InvariantCulture, [ref]$oldOpacity) -and
            $oldOpacity -ge 0.1 -and $oldOpacity -le 0.95) {
            $opacity = [int][Math]::Round($oldOpacity * 100)
        }
    }
    $background = $old.PSObject.Properties['backgroundType']
    $imagePath = ''
    if ($null -ne $background -and $background.Value -eq 'image') {
        $imageProperty = $old.PSObject.Properties['backgroundValue']
        if ($null -ne $imageProperty -and ![string]::IsNullOrWhiteSpace($imageProperty.Value)) {
            $imageValue = [string]$imageProperty.Value
            if ($imageValue -match '^https?://[^\r\n]+$') {
                $imagePath = $imageValue
            } else {
                $imageBytes = Read-LegacyImage $imageValue
                $newImage = Join-Path $Destination ('background-' + [Guid]::NewGuid().ToString('N') + '.img')
                [IO.File]::WriteAllBytes($newImage, $imageBytes)
                $imagePath = $newImage
            }
        }
    }

    $skipEyeMinutes = 5
    if ($null -ne $backup) {
        foreach ($line in [IO.File]::ReadAllLines($backup, $encoding)) {
            if ($line -match '^skipEyeMinutes=(\d{1,3})$' -and [int]$Matches[1] -le 600) {
                $skipEyeMinutes = [int]$Matches[1]
            }
        }
    }
    $pendingSettings = Join-Path $Destination ('settings-' + [Guid]::NewGuid().ToString('N') + '.tmp')
    [IO.File]::WriteAllLines($pendingSettings, [string[]]@(
        "eyeMin=$eyeMin", "eyeMax=$eyeMax", "breakMinutes=$breakMinutes",
        "restSeconds=$restSeconds", "idleMinutes=$idleMinutes", "skipEyeMinutes=$skipEyeMinutes",
        "opacity=$opacity", "imagePath=$imagePath"), $encoding)
    if ($null -ne $backup) {
        [IO.File]::Replace($pendingSettings, $destinationSettings, [NullString]::Value)
    } else {
        [IO.File]::Move($pendingSettings, $destinationSettings)
    }
    $committed = $true
    Write-Output 'Time Management settings imported. Restart FocusInterval to load them.'
    if ($null -ne $backup) {
        Write-Output "Previous FocusInterval settings: $backup"
    }
} finally {
    if (!$committed -and $null -ne $newImage) {
        [IO.File]::Delete($newImage)
    }
    if ($null -ne $pendingSettings) {
        [IO.File]::Delete($pendingSettings)
    }
    $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    if ([IO.Path]::GetDirectoryName($work) -ieq $tempRoot.TrimEnd('\') -and
        [IO.Path]::GetFileName($work) -match '^FocusInterval-import-[0-9a-f]{32}$') {
        for ($attempt = 0; $attempt -lt 20 -and [IO.Directory]::Exists($work); $attempt++) {
            try {
                [IO.Directory]::Delete($work, $true)
            } catch [IO.IOException] {
                Start-Sleep -Milliseconds 250
            } catch [UnauthorizedAccessException] {
                Start-Sleep -Milliseconds 250
            }
        }
        if ([IO.Directory]::Exists($work)) {
            Write-Warning "Could not remove the temporary settings copy: $work"
        }
    }
}
