# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Test nativeprobe with the RDP server of this Windows computer.
#
#   tests/interop/windows.ps1 NATIVEPROBE [DIRECTORY]
#
# The pictures go to the directory.
#
# The script permits remote connections, makes a user with a random
# password, and changes the desktop of all users to a command window. It removes
# only the user at the end. Thus start it only on a computer for tests. It needs
# Windows Server, because other versions permit only one user at a time.
param([Parameter(Mandatory)][string] $Probe, [string] $Directory = "$env:TEMP\solidvnc-rdp")
$ErrorActionPreference = 'Stop'
$Probe = (Resolve-Path $Probe).Path
$user = 'solidvnc-test'
$typed = Join-Path $env:PUBLIC 'typed.txt'
$copied = Join-Path $env:PUBLIC 'copied.txt'
$wave = Join-Path $env:PUBLIC 'tone.wav'
$script:failed = $false
$start = Get-Date
$work = (New-Item -ItemType Directory -Force $Directory).FullName
Remove-Item $typed, $copied -ErrorAction Ignore

<#
Show one result.
  Name     The name of the test.
  Correct  True if the test was successful.
  Log      The output of the program, for a failure.
#>
function Show-Result([string] $Name, [bool] $Correct, $Log) {
    if ($Correct) { Write-Host "ok      $Name"; return }
    Write-Host "FAILED  $Name"
    $Log | Out-Host
    $script:failed = $true
}

<#
Connect to the server, and return the output of the program.
  Options  The options of nativeprobe.
#>
function Connect-Probe([string[]] $Options) {
    $ErrorActionPreference = 'Continue'
    & $Probe @Options '127.0.0.1::3389' 2>&1 | ForEach-Object { "$_" }
}

<#
Count the different colors of a PPM picture, in a part of its pixels.
  Path  The path of the file.
#>
function Measure-Colors([string] $Path) {
    if (-not (Test-Path $Path)) { return 0 }
    $data = [IO.File]::ReadAllBytes($Path)
    $colors = [Collections.Generic.HashSet[int]]::new()
    for ($i = 15; $i + 2 -lt $data.Length; $i += 9) {
        [void] $colors.Add($data[$i] * 65536 + $data[$i + 1] * 256 + $data[$i + 2])
    }
    $colors.Count
}

$env:PROBE_USER = $user
$env:PROBE_PASSWORD = 'Aa1-' + [Guid]::NewGuid()
$password = ConvertTo-SecureString $env:PROBE_PASSWORD -AsPlainText -Force
New-LocalUser $user -Password $password | Out-Null
try {
    # S-1-5-32-555 is the group "Remote Desktop Users" in all languages.
    Add-LocalGroupMember -SID S-1-5-32-555 -Member $user
    $server = 'HKLM:\SYSTEM\CurrentControlSet\Control\Terminal Server'
    Set-ItemProperty $server fDenyTSConnections 0
    Set-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon' Shell 'cmd.exe'
    Start-Service TermService

    # Each number of color bits has its own compression. The first sign-in is
    # slow, because Windows makes the files of the user.
    $quiet = 20000
    foreach ($bits in 32, 24, 16) {
        $picture = Join-Path $work "$bits.ppm"
        $log = Connect-Probe '-d', $bits, '-g', '1000x700', '-q', $quiet, '-t', '120', '-o', $picture
        $count = Measure-Colors $picture
        Show-Result "picture-$bits ($count colors)" ($count -ge 2) $log
        $quiet = 4000
    }
    $log = Connect-Probe '-g', '1000x700', '-q', '5000', '-s', '900x600'
    Show-Result 'new-size' ("$log" -match 'size: 900x600') $log
    foreach ($early in 32, 64, 96, 608) {
        $env:PROBE_EARLY = $early
        $log = Connect-Probe '-g', '1000x700', '-q', '5000', '-s', '900x600'
        Show-Result "new-size-$early" ("$log" -match 'size: 900x600') $log
    }
    $env:PROBE_EARLY = $null

    # Windows does not always make the command window active after a new
    # connection, thus click on its title.
    $log = Connect-Probe '-g', '1000x700', '-q', '5000', '-l', '200,68', '-o',
        (Join-Path $work 'typed.ppm'), '-k', "echo typed {}~#>$typed`n"
    # An incorrect command makes an empty file.
    $text = if (Test-Path $typed) { "$(Get-Content $typed -Raw)" } else { '' }
    Show-Result 'mouse-and-keyboard' ($text.Trim() -eq 'typed {}~#') ($log + $text)

    # The commands copy the clipboard to a file, and then put a new text in it.
    $log = Connect-Probe '-g', '1000x700', '-q', '6000', '-l', '200,68', '-c', 'from the client', '-k',
        "powershell -c `"Get-Clipboard >$copied; 'from the server' | Set-Clipboard`"`n"
    $text = if (Test-Path $copied) { "$(Get-Content $copied -Raw)" } else { '' }
    Show-Result 'clipboard-to-server' ($text.Trim() -eq 'from the client') ($log + $text)
    Show-Result 'clipboard-from-server' ($log -contains 'clipboard: from the server') $log

    # Play two seconds of sound, with a constant value for each channel.
    Start-Service Audiosrv
    $policy = 'HKLM:\SOFTWARE\Policies\Microsoft\Windows NT\Terminal Services'
    Get-Service Audiosrv, AudioEndpointBuilder | Out-Host
    Get-ItemProperty "$server\WinStations\RDP-Tcp" | Format-List fDisable* | Out-Host
    Get-ItemProperty $policy -ErrorAction Ignore | Format-List | Out-Host
    $tone = [IO.MemoryStream]::new()
    $out = [IO.BinaryWriter]::new($tone)
    $bytes = 2 * 44100 * 4
    $out.Write([Text.Encoding]::ASCII.GetBytes('RIFF')); $out.Write([int] ($bytes + 36))
    $out.Write([Text.Encoding]::ASCII.GetBytes('WAVEfmt ')); $out.Write(16)
    foreach ($value in 1, 2) { $out.Write([int16] $value) }
    $out.Write(44100); $out.Write(44100 * 4)
    foreach ($value in 4, 16) { $out.Write([int16] $value) }
    $out.Write([Text.Encoding]::ASCII.GetBytes('data')); $out.Write([int] $bytes)
    for ($i = 0; $i -lt $bytes; $i += 4) { $out.Write([int16] 1000); $out.Write([int16] -2000) }
    [IO.File]::WriteAllBytes($wave, $tone.ToArray())
    $sound = Join-Path $work 'sound.raw'
    $log = Connect-Probe '-g', '1000x700', '-q', '6000', '-l', '200,68', '-a', $sound, '-k',
        "powershell -c `"(New-Object Media.SoundPlayer '$wave').PlaySync()`" >$typed 2>&1`n"
    Get-Content $typed -ErrorAction Ignore | Out-Host
    $data = if (Test-Path $sound) { [IO.File]::ReadAllBytes($sound) } else { [byte[]]::new(0) }
    # Windows mixes the sound, thus the values can change a little.
    $correct = 0
    for ($i = 0; $i + 3 -lt $data.Length; $i += 4) {
        if ([Math]::Abs([BitConverter]::ToInt16($data, $i) - 1000) -lt 20 -and
            [Math]::Abs([BitConverter]::ToInt16($data, $i + 2) + 2000) -lt 20) { $correct++ }
    }
    $log | Where-Object { $_ -match 'TRACE' } | Out-Host
    New-Item $policy -Force | Out-Null
    Set-ItemProperty $policy fDisableCam 0 -Type DWord
    Set-ItemProperty "$server\WinStations\RDP-Tcp" fDisableCam 0 -Type DWord
    Write-Host 'With the policy:'
    $second = Join-Path $work 'sound2.raw'
    Connect-Probe '-g', '1000x700', '-q', '6000', '-l', '200,68', '-a', $second, '-k',
        "powershell -c `"(New-Object Media.SoundPlayer '$wave').PlaySync()`" >$typed 2>&1`n" | Out-Host
    Get-Content $typed -ErrorAction Ignore | Out-Host
    Write-Host "Size: $((Get-Item $second -ErrorAction Ignore).Length)"
    Show-Result "sound ($correct of $($data.Length / 4) samples)" ($correct -gt 44100) $log

    $env:PROBE_PASSWORD = 'wrong'
    $log = Connect-Probe '-t', '20'
    Show-Result 'wrong-password' ("$log" -match 'did not accept the user name') $log
    if ($script:failed) {
        # The server tells only its own event log why it refused a connection.
        $logs = 'Microsoft-Windows-TerminalServices-*', 'Microsoft-Windows-RemoteDesktopServices-*'
        Get-WinEvent -ListLog $logs -ErrorAction Ignore | Where-Object RecordCount | ForEach-Object {
            Get-WinEvent -MaxEvents 40 -FilterHashtable @{ LogName = $_.LogName; StartTime = $start } `
                -ErrorAction Ignore | Format-List LogName, TimeCreated, Id, Message | Out-Host
        }
    }
} finally {
    Remove-LocalUser $user
}
exit [int] $script:failed
