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
$photo = Join-Path $env:PUBLIC 'photo.png'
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
    $all = & $Probe @Options '127.0.0.1::3389' 2>&1 | ForEach-Object { "$_" }
    $all | Where-Object { $_ -match '^trace' } | ForEach-Object { $f = $_ -split ' '
        [pscustomobject]@{ Kind = "$($f[1]) encoding $($f[3])"; Size = [int] $f[5] } } |
        Group-Object Kind | ForEach-Object { Write-Host "  trace $($_.Name): $($_.Count), $(($_.Group | Measure-Object Size -Sum).Sum) bytes" }
    $all | Where-Object { $_ -notmatch '^trace' }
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

<#
Get the mean difference between two PPM pictures, for a part of their pixels.
  First   The path of a picture.
  Second  The path of a picture with the same size.
#>
function Measure-Difference([string] $First, [string] $Second) {
    if (-not ((Test-Path $First) -and (Test-Path $Second))) { return 255 }
    [byte[]] $a = [IO.File]::ReadAllBytes($First)
    [byte[]] $b = [IO.File]::ReadAllBytes($Second)
    if ($a.Length -ne $b.Length) { return 255 }
    $sum = 0
    $count = 0
    for ($i = 15; $i -lt $a.Length; $i += 7) {
        $sum += [Math]::Abs([int] $a[$i] - [int] $b[$i])
        $count++
    }
    [Math]::Round($sum / $count, 2)
}

<#
Make a picture that is similar to a photo: a small number of random colors,
with smooth changes between them.
  Path  The path of the PNG file.
#>
function New-Photo([string] $Path) {
    Add-Type -AssemblyName System.Drawing
    $random = [Random]::new(1)
    $small = [Drawing.Bitmap]::new(24, 16)
    for ($y = 0; $y -lt 16; $y++) {
        for ($x = 0; $x -lt 24; $x++) {
            $small.SetPixel($x, $y, [Drawing.Color]::FromArgb($random.Next(256), $random.Next(256),
                $random.Next(256)))
        }
    }
    [Drawing.Bitmap]::new($small, 720, 480).Save($Path)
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

    # Show a photo. With 32 bits Windows uses the graphics pipeline, which has
    # lossy encodings. With 24 bits it sends bitmaps, which are exact.
    New-Photo $photo
    $window = "`$f = New-Object Windows.Forms.Form; `$f.WindowState = 'Maximized'; " +
        "`$f.BackgroundImage = [Drawing.Image]::FromFile('$photo'); [void] `$f.ShowDialog()"
    $log = Connect-Probe '-g', '1000x700', '-q', '6000', '-l', '200,68', '-k',
        "start powershell -sta -c `"Add-Type -A System.Windows.Forms; $window`"`n"
    Show-Result 'open-photo' ("$log" -notmatch 'nativeprobe:') $log
    $pictures = foreach ($bits in 32, 24) {
        $picture = Join-Path $work "photo-$bits.ppm"
        $env:TRACE_FILE = Join-Path $work "photo-$bits.trace"
        $log = Connect-Probe '-d', $bits, '-g', '1000x700', '-q', '5000', '-o', $picture
        $picture
    }
    $env:TRACE_FILE = ''
    foreach ($file in (Join-Path $work 'photo-32.trace'), $pictures[0], $pictures[1]) {
        $memory = [IO.MemoryStream]::new()
        $zip = [IO.Compression.GZipStream]::new($memory, [IO.Compression.CompressionLevel]::Optimal)
        $bytes = [IO.File]::ReadAllBytes($file)
        $zip.Write($bytes, 0, $bytes.Length); $zip.Dispose()
        $text = [Convert]::ToBase64String($memory.ToArray())
        for ($i = 0; $i -lt $text.Length; $i += 4000) {
            Write-Host "DUMP $(Split-Path -Leaf $file) $($text.Substring($i, [Math]::Min(4000, $text.Length - $i)))"
        }
    }
    $count = Measure-Colors $pictures[1]
    $difference = Measure-Difference $pictures[0] $pictures[1]
    Show-Result "photo ($count colors, mean difference $difference)" (
        $count -gt 1000 -and $difference -lt 4) $log
    # Close the window of the test user, and no program of a different session.
    $own = (Get-Process -Id $PID).SessionId
    Get-Process powershell -ErrorAction Ignore | Where-Object SessionId -ne $own | Stop-Process -Force

    # Play two seconds of sound, with a constant value for each channel.
    Start-Service Audiosrv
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
        "powershell -c `"(New-Object Media.SoundPlayer '$wave').PlaySync()`"`n"
    # The type keeps the bytes in one array. Without it, each read copies them all.
    [byte[]] $data = @()
    if (Test-Path $sound) { $data = [IO.File]::ReadAllBytes($sound) }
    # Windows mixes the sound, thus the values can change a little.
    $correct = 0
    for ($i = 0; $i + 3 -lt $data.Length; $i += 4) {
        if ([Math]::Abs([BitConverter]::ToInt16($data, $i) - 1000) -lt 20 -and
            [Math]::Abs([BitConverter]::ToInt16($data, $i + 2) + 2000) -lt 20) { $correct++ }
    }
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
