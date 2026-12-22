# SPDX-License-Identifier: GPL-3.0-only
# SSX Tricky Vita: makes the game files for the PS Vita from your own SSX Tricky disc image (original Xbox, USA).
#
# Start it with "Prepare SSX Tricky.bat" (double-click, or drag the .iso onto it). It
#   1. checks that the disc image is the right version,
#   2. unpacks the game into data.idx, data.000, data.001 and data.002,
#   3. converts the videos to .mp4, which the Vita plays smoothly: the intro and the rider clips, and the 18 bonus videos of
#      the menu "DVD Content" if you want them,
#   4. puts everything straight on the Vita (USB) or into a folder.
# The disc image is only read, never changed. Nothing is uploaded. The only download is FFmpeg, the video converter
# (about 120 MB, once, checked against its SHA-256), and only when videos are converted.
#
# Without questions:
#   powershell -NoProfile -ExecutionPolicy Bypass -File prepare.ps1 -Iso <file> -Out <folder> [-Dvd] [-NoVideos] [-Force]
#     -Out       the folder that gets the files. On the Vita that is <drive>:\data\SSXTricky
#     -Dvd       the DVD content as well (18 bonus videos, 44 minutes). You can add it later: start again with -Dvd
#     -NoVideos  convert nothing: the game then plays the original videos, less smoothly
#     -Force     make the files again even when they are already there
#     -Ffmpeg    an ffmpeg.exe of your own instead of the download
# Needs Windows PowerShell 5.1 (part of Windows 10 and 11).
param(
    [Parameter(Position = 0)][string]$Iso = "",
    [string]$Out = "",
    [switch]$NoVideos,
    [switch]$Dvd,
    [switch]$Force,
    [string]$Ffmpeg = ""
)
$ErrorActionPreference = "Stop"

# ---- What the right disc looks like ----
$Sector = 2048
$Magic = "MICROSOFT*XBOX*MEDIA"
$Partitions = @(0L, 0x18300000L, 0x0FD90000L, 0x02080000L)   # game partition only (xiso), then full disc images
$XbeSha256 = "0128bbf6f86cc27307156f9206245115a9950541317d05b7037cab6ef063c84a"
$ChunkSize = 1GB                                             # below FAT32's limit for one file
$KnownSha256 = @{
    "data.000" = "ba2f62f09e1b2fae15e963de6506f4c5f8223bb03f53b52327202f6e134175b6"
    "data.001" = "6e60b69d0fa959b69977f0af8bfeb39c2c178fea5a340a9187811c3e072383aa"
    "data.002" = "c9b8ea50491e3e69f2112deb043d2bfa1aa51c69989168306619f3d1a32c2299"
}
# The same without the original DVD content, which nothing needs once the videos are converted.
$KnownSha256Lean = @{
    "data.000" = "ba2f62f09e1b2fae15e963de6506f4c5f8223bb03f53b52327202f6e134175b6"
    "data.001" = "7c4d9f6dd7060fde58f13d949d6b68dbc95cf764c6403e48577dfd8f8c99e834"
}
$DvdMovies = @("evolve", "tricks", "tracks", "charactr", "audio", "music", "sled2pr", "nbapromo", "cv_brod", "cv_eddi",
               "cv_elis", "cv_luth", "cv_mac", "cv_mari", "cv_moby", "cv_psym", "cv_seei", "cv_zoe")
$DvdContent = $DvdMovies | ForEach-Object { "data/video/$_.mpc" }
$Movies = @("eabig", "ssxintro", "rr_brod", "rr_eddi", "rr_elis", "rr_jp", "rr_kaor", "rr_luth", "rr_mac", "rr_mari",
            "rr_moby", "rr_psym", "rr_seei", "rr_zoe")
$DvdSpace = 1100MB                                           # the bonus videos, converted
$MovieLimit = 512MB                                          # the game's player takes no larger file

$FfmpegUrl = "https://github.com/GyanD/codexffmpeg/releases/download/9.1/ffmpeg-9.1-essentials_build.zip"
$FfmpegSha256 = "b9bbbb3acece000cbeec994f856649354e52c773807841e78908374b24d658fd"

# ---- Small helpers ----
function Say([string]$text = "", [string]$colour = "Gray") { Write-Host $text -ForegroundColor $colour }
function Stop-With([string]$text) { throw (New-Object System.ApplicationException($text)) }
function Format-Size([double]$n) { if ($n -ge 1e9) { "{0:N1} GB" -f ($n / 1e9) } else { "{0:N0} MB" -f ($n / 1e6) } }
function Get-Hex([byte[]]$b) { ([BitConverter]::ToString($b) -replace "-", "").ToLower() }

function Ask-Choice([string]$question, [string[]]$options) {
    Say ""
    Say $question Cyan
    for ($i = 0; $i -lt $options.Count; $i++) { Say ("  {0}. {1}" -f ($i + 1), $options[$i]) White }
    while ($true) {
        $answer = "$(Read-Host ("Type a number (1-{0}) and press Enter" -f $options.Count))".Trim()
        $n = 0
        if ([int]::TryParse($answer, [ref]$n) -and $n -ge 1 -and $n -le $options.Count) { return $n }
    }
}

function Show-Dialog($dialog) {
    # An owner that stays in front, or the dialog can open behind the console window.
    $owner = New-Object System.Windows.Forms.Form
    $owner.TopMost = $true; $owner.ShowInTaskbar = $false; $owner.Opacity = 0; $owner.StartPosition = "CenterScreen"
    $owner.Show(); $owner.Activate()
    try { return ($dialog.ShowDialog($owner) -eq [System.Windows.Forms.DialogResult]::OK) } finally { $owner.Dispose() }
}

$script:progressAt = [DateTime]::MinValue
function Show-Progress([string]$what, [double]$done, [double]$all, [switch]$Last) {
    if ([Console]::IsOutputRedirected) { return }
    $now = [DateTime]::UtcNow
    if (-not $Last -and ($now - $script:progressAt).TotalMilliseconds -lt 250) { return }
    $script:progressAt = $now
    $line = "  {0,3:N0} %  {1}" -f [Math]::Floor(100 * [Math]::Min(1, $done / $all)), $what
    [Console]::Write("`r" + $line.PadRight(60))
    if ($Last) { [Console]::WriteLine() }
}

# ---- Reading the disc image ----
function Read-Bytes([IO.Stream]$f, [long]$at, [int]$n) {
    $b = New-Object byte[] $n
    $f.Position = $at
    $have = 0
    while ($have -lt $n) {
        $got = $f.Read($b, $have, $n - $have)
        if ($got -le 0) { Stop-With "The disc image ends too early. It is incomplete or damaged." }
        $have += $got
    }
    return ,$b
}

# Every file on the disc: path (small letters), place in the image, size.
function Read-Disc([IO.Stream]$f) {
    $damaged = "The disc image has a damaged folder table."
    $base = $null
    foreach ($p in $Partitions) {
        $at = $p + 32 * $Sector
        if ($f.Length -lt $at + $Sector) { continue }
        if ([Text.Encoding]::ASCII.GetString((Read-Bytes $f $at $Magic.Length)) -ceq $Magic) { $base = $p; break }
    }
    if ($null -eq $base) { Stop-With "This is not an original Xbox disc image. You need SSX Tricky for the original Xbox (USA) as an .iso file." }
    $head = Read-Bytes $f ($base + 32 * $Sector + $Magic.Length) 8
    $files = New-Object System.Collections.ArrayList
    $seen = @{}
    $folders = New-Object System.Collections.Stack
    $folders.Push(@("", [long][BitConverter]::ToUInt32($head, 0), [long][BitConverter]::ToUInt32($head, 4)))
    while ($folders.Count) {
        $folder, $start, $size = $folders.Pop()
        if ($size -eq 0) { continue }
        if ($size -gt 16MB -or $seen.ContainsKey("$start/$size")) { Stop-With $damaged }
        $seen["$start/$size"] = 1
        $table = Read-Bytes $f ($base + $start * $Sector) ([int]$size)
        # Each folder is a binary tree; "left" and "right" count in steps of four bytes.
        $todo = New-Object System.Collections.Stack
        $todo.Push(0)
        $visited = @{}
        while ($todo.Count) {
            $o = $todo.Pop()
            if ($o + 14 -gt $table.Length -or $visited.ContainsKey($o)) { continue }
            $visited[$o] = 1
            $left = [int][BitConverter]::ToUInt16($table, $o)
            $right = [int][BitConverter]::ToUInt16($table, $o + 2)
            if ($left -eq 0xFFFF -and $right -eq 0xFFFF) { continue }
            $first = [long][BitConverter]::ToUInt32($table, $o + 4)
            $length = [long][BitConverter]::ToUInt32($table, $o + 8)
            $nameLength = [int]$table[$o + 13]
            if ($o + 14 + $nameLength -gt $table.Length) { Stop-With $damaged }
            $name = [Text.Encoding]::ASCII.GetString($table, $o + 14, $nameLength).ToLowerInvariant()
            if ($name -eq "" -or $name -eq "." -or $name -eq ".." -or $name -match '[/\\:\x00-\x1f]') { Stop-With $damaged }
            $path = if ($folder) { "$folder/$name" } else { $name }
            if ($path.Length -gt 241) { Stop-With $damaged }
            if ($table[$o + 12] -band 0x10) { $folders.Push(@($path, $first, $length)) }
            else {
                $at = $base + $first * $Sector
                if ($at + $length -gt $f.Length) { Stop-With "The disc image is incomplete: $path is cut off. Make the image again." }
                [void]$files.Add([pscustomobject]@{ Path = $path; At = $at; Size = $length })
            }
            if ($left) { $todo.Push($left * 4) }
            if ($right) { $todo.Push($right * 4) }
        }
    }
    # The game searches the list by name, so it has to be in plain byte order.
    $paths = [string[]]@($files | ForEach-Object { $_.Path })
    [Array]::Sort($paths, [StringComparer]::Ordinal)
    $byPath = @{}
    foreach ($e in $files) { if ($byPath.ContainsKey($e.Path)) { Stop-With $damaged }; $byPath[$e.Path] = $e }
    return ,@($paths | ForEach-Object { $byPath[$_] })
}

function Test-Version([IO.Stream]$f, $files) {
    $xbe = $files | Where-Object { $_.Path -ceq "default.xbe" }
    if (-not $xbe -or $xbe.Size -gt 64MB) { Stop-With "There is no game on this Xbox disc image (default.xbe is missing)." }
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $hash = Get-Hex $sha.ComputeHash((Read-Bytes $f $xbe.At ([int]$xbe.Size))) } finally { $sha.Dispose() }
    if ($hash -ne $XbeSha256) {
        Stop-With "This is a different version or a different game. Only SSX Tricky for the original Xbox, USA release, works. (default.xbe has SHA-256 $hash)"
    }
}

# ---- The game files ----
# data.idx: "OTI1", the number of files, then 256 bytes for each: name, place in the data files (joined), size.
function New-Index($files) {
    $b = New-Object byte[] (8 + 256 * $files.Count)
    [Text.Encoding]::ASCII.GetBytes("OTI1").CopyTo($b, 0)
    [BitConverter]::GetBytes([uint32]$files.Count).CopyTo($b, 4)
    $o = 8; $at = 0L
    foreach ($e in $files) {
        [Text.Encoding]::ASCII.GetBytes($e.Path).CopyTo($b, $o)
        [BitConverter]::GetBytes([uint64]$at).CopyTo($b, $o + 244)
        [BitConverter]::GetBytes([uint32]$e.Size).CopyTo($b, $o + 252)
        $o += 256; $at += $e.Size
    }
    return ,$b
}

function Get-ChunkSizes([long]$total) {
    $sizes = @()
    while ($total -gt 0) { $n = [Math]::Min([long]$ChunkSize, $total); $sizes += $n; $total -= $n }
    return ,$sizes
}

# The same index, and data files of the right size: an earlier run got to the end (it writes the index last).
function Test-Pack([string]$folder, [byte[]]$index, $sizes) {
    $path = Join-Path $folder "data.idx"
    if (-not (Test-Path -LiteralPath $path) -or (Get-Item -LiteralPath $path).Length -ne $index.Length) { return $false }
    if ([Convert]::ToBase64String([IO.File]::ReadAllBytes($path)) -cne [Convert]::ToBase64String($index)) { return $false }
    for ($i = 0; $i -lt $sizes.Count; $i++) {
        $part = Join-Path $folder ("data.{0:000}" -f $i)
        if (-not (Test-Path -LiteralPath $part) -or (Get-Item -LiteralPath $part).Length -ne $sizes[$i]) { return $false }
    }
    return $true
}

function Write-Pack([IO.Stream]$f, $files, [string]$folder, [byte[]]$index, [long]$total, $known) {
    $idx = Join-Path $folder "data.idx"
    # Without its index the game does not start, so a run that breaks off can never pass for a finished one.
    if (Test-Path -LiteralPath $idx) { Remove-Item -LiteralPath $idx -Force }
    $buffer = New-Object byte[] 4MB
    $hashes = @{}
    $chunk = $null; $sha = $null; $name = ""; $at = 0L
    $clock = [Diagnostics.Stopwatch]::StartNew()
    try {
        foreach ($e in $files) {
            $f.Position = $e.At
            $left = [long]$e.Size
            while ($left -gt 0) {
                if ($at % $ChunkSize -eq 0) {
                    if ($chunk) {
                        $chunk.Dispose(); $chunk = $null
                        [void]$sha.TransformFinalBlock($buffer, 0, 0); $hashes[$name] = Get-Hex $sha.Hash; $sha.Dispose()
                    }
                    $name = "data.{0:000}" -f [int]($at / $ChunkSize)
                    $chunk = New-Object IO.FileStream((Join-Path $folder $name), [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::None, 65536)
                    $sha = New-Object Security.Cryptography.SHA256Cng
                }
                $n = [int][Math]::Min([Math]::Min($left, [long]$buffer.Length), [long]($ChunkSize - $at % $ChunkSize))
                $n = $f.Read($buffer, 0, $n)
                if ($n -le 0) { Stop-With "The disc image ends too early. It is incomplete or damaged." }
                $chunk.Write($buffer, 0, $n)
                [void]$sha.TransformBlock($buffer, 0, $n, $null, 0)
                $at += $n; $left -= $n
                Show-Progress ("{0} of {1}, {2:N0} MB/s" -f (Format-Size $at), (Format-Size $total), ($at / 1e6 / [Math]::Max(0.1, $clock.Elapsed.TotalSeconds))) $at $total
            }
        }
        $chunk.Flush($true)
        [void]$sha.TransformFinalBlock($buffer, 0, 0); $hashes[$name] = Get-Hex $sha.Hash
    } finally {
        if ($chunk) { $chunk.Dispose() }
        if ($sha) { $sha.Dispose() }
    }
    Show-Progress (Format-Size $total) 1 1 -Last
    $bad = @($hashes.Keys | Where-Object { $hashes[$_] -ne $known[$_] } | Sort-Object)
    if ($bad.Count) {
        Stop-With ("The files on this disc image are not the original ones ({0} differs). The image is damaged or was changed. The game files are not finished: use an untouched image of the disc." -f ($bad -join ", "))
    }
    $temporary = Join-Path $folder "data.tmp"
    [IO.File]::WriteAllBytes($temporary, $index)
    Move-Item -LiteralPath $temporary -Destination $idx -Force
}

# ---- The videos ----
function Invoke-Tool([string]$exe, [string[]]$arguments) {
    # Windows PowerShell makes an exception of every line a program prints as an error under "Stop": go by the exit code.
    $ErrorActionPreference = "Continue"
    $lines = & $exe @arguments 2>&1 | ForEach-Object { "$_" }
    return [pscustomobject]@{ Code = $LASTEXITCODE; Text = ($lines | Out-String).Trim() }
}

function Get-Ffmpeg {
    if ($Ffmpeg) {
        if (-not (Test-Path -LiteralPath $Ffmpeg -PathType Leaf)) { Stop-With "There is no file $Ffmpeg" }
        return (Resolve-Path -LiteralPath $Ffmpeg).ProviderPath
    }
    $place = Join-Path $PSScriptRoot "ffmpeg"
    $exe = Join-Path $place "ffmpeg.exe"
    if (Test-Path -LiteralPath $exe) { return $exe }
    try { [void][IO.Directory]::CreateDirectory($place) }
    catch { Stop-With "Cannot write beside this script ($PSScriptRoot). Unzip it into a normal folder, such as one on your desktop." }
    $zip = Join-Path $place "ffmpeg.zip"
    Say "  Downloading FFmpeg 9.1, the video converter (about 120 MB, only this once)..."
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
    $ProgressPreference = "SilentlyContinue"
    try { Invoke-WebRequest -Uri $FfmpegUrl -OutFile $zip -UseBasicParsing }
    catch {
        Remove-Item -LiteralPath $zip -Force -ErrorAction SilentlyContinue
        Stop-With "FFmpeg could not be downloaded: $($_.Exception.Message)"
    }
    if ((Get-FileHash -Algorithm SHA256 -LiteralPath $zip).Hash.ToLower() -ne $FfmpegSha256) {
        Remove-Item -LiteralPath $zip -Force
        Stop-With "The FFmpeg download is not the expected file, so it was deleted."
    }
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $archive = [IO.Compression.ZipFile]::OpenRead($zip)
    try {
        foreach ($entry in $archive.Entries) {
            if ($entry.FullName -match '/bin/ffmpeg\.exe$') { [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, "$exe.part", $true) }
            elseif ($entry.FullName -match '^[^/]+/LICENSE(\.txt)?$') { [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $place "LICENSE.txt"), $true) }
        }
    } finally { $archive.Dispose() }
    Remove-Item -LiteralPath $zip -Force
    if (-not (Test-Path -LiteralPath "$exe.part")) { Stop-With "ffmpeg.exe was not in the download." }
    Move-Item -LiteralPath "$exe.part" -Destination $exe -Force
    return $exe
}

function Add-Chunk([IO.Stream]$to, [byte[]]$tag, [byte[]]$first, [byte[]]$b, [int]$from, [int]$count) {
    $to.Write($tag, 0, 4)
    $to.Write([BitConverter]::GetBytes([uint32](8 + $first.Length + $count)), 0, 4)
    if ($first.Length) { $to.Write($first, 0, $first.Length) }
    if ($count) { $to.Write($b, $from, $count) }
}

# The game's videos are MPEG-2 pictures and sound with 2 or 6 channels, in tagged chunks (4 letters, size). The converter gets the
# pictures and each sound channel as a file of its own.
function Split-Movie([byte[]]$b, [string]$folder) {
    $video = Join-Path $folder "video.m2v"
    $pictures = [IO.File]::Create($video)
    $channels = @(); $paths = @()
    $none = New-Object byte[] 0
    try {
        $p = 0
        while ($p -lt $b.Length) {
            if ($p + 8 -gt $b.Length) { Stop-With "the video is damaged" }
            $letters = New-Object byte[] 4
            [Array]::Copy($b, $p, $letters, 0, 4)
            $tag = [Text.Encoding]::ASCII.GetString($letters)
            $size = [long][BitConverter]::ToUInt32($b, $p + 4)
            if ($size -lt 8 -or $p + $size -gt $b.Length) { Stop-With "the video is damaged" }
            $o = $p + 8; $n = [int]$size - 8; $end = $o + $n
            if ($tag -ceq "MPCh") { $pictures.Write($b, $o, $n) }
            elseif ($tag -ceq "SCHl") {
                # Sound header: the byte after 82 01 is the number of channels.
                $c = $o
                while ($c + 2 -lt $end -and -not ($b[$c] -eq 0x82 -and $b[$c + 1] -eq 1)) { $c++ }
                $c += 2
                if ($channels.Count -or $c -ge $end -or ($b[$c] -ne 2 -and $b[$c] -ne 6)) { Stop-With "the video has unknown sound" }
                $header = New-Object byte[] $n
                [Array]::Copy($b, $o, $header, 0, $n)
                $header[$c - $o] = 1
                for ($i = 0; $i -lt $b[$c]; $i++) {
                    $paths += (Join-Path $folder "ch$i.ea")
                    $channels += [IO.File]::Create($paths[$i])
                    Add-Chunk $channels[$i] $letters $header $b 0 0
                }
            }
            elseif ($tag -ceq "SCDl" -and $channels.Count) {
                # Sound data: the number of samples, where each channel starts, then the channels one after the other.
                $data = $o + 4 + 4 * $channels.Count
                if ($data -gt $end) { Stop-With "the video has damaged sound" }
                $first = New-Object byte[] 8
                [Array]::Copy($b, $o, $first, 0, 4)
                # One video ends with a block of a single sample, which FFmpeg refuses. Less than a full step (28 samples) is not heard.
                if ([BitConverter]::ToUInt32($first, 0) -lt 28) { $p += [int]$size; continue }
                for ($i = 0; $i -lt $channels.Count; $i++) {
                    $from = [long][BitConverter]::ToUInt32($b, $o + 4 + 4 * $i)
                    $to = if ($i + 1 -lt $channels.Count) { [long][BitConverter]::ToUInt32($b, $o + 8 + 4 * $i) } else { [long]($end - $data) }
                    if (($i -eq 0 -and $from -ne 0) -or $to -le $from -or $data + $to -gt $end) { Stop-With "the video has damaged sound" }
                    Add-Chunk $channels[$i] $letters $first $b ([int]($data + $from)) ([int]($to - $from))
                }
            }
            elseif (($tag -ceq "SCCl" -or $tag -ceq "SCEl") -and $channels.Count) {
                foreach ($s in $channels) { Add-Chunk $s $letters $none $b $o $n }
            }
            else { Stop-With "the video has unknown data" }
            $p += [int]$size
        }
    } finally {
        $pictures.Dispose()
        foreach ($s in $channels) { $s.Dispose() }
    }
    if (-not $paths.Count) { Stop-With "the video has no sound" }
    return [pscustomobject]@{ Video = $video; Sound = $paths }
}

# 576x432 H.264 (baseline) with 48 kHz stereo AAC: exactly what the game's player takes.
function Convert-Movie([string]$exe, $parts, [string]$target) {
    $count = @($parts.Sound).Count
    if ($count -eq 2) { $layout = "stereo"; $places = "FL", "FR" } else { $layout = "5.1"; $places = "FL", "FR", "FC", "LFE", "BL", "BR" }
    $links = ""; $map = @()
    for ($i = 0; $i -lt $count; $i++) { $links += "[{0}:a:0]" -f ($i + 1); $map += "{0}.0-{1}" -f $i, $places[$i] }
    $sound = "{0}join=inputs={1}:channel_layout={2}:map={3}" -f $links, $count, $layout, ($map -join "|")
    if ($count -eq 6) { $sound += ",pan=stereo|FL<FL+0.70710678*FC+0.70710678*BL|FR<FR+0.70710678*FC+0.70710678*BR" }
    $a = @("-nostdin", "-y", "-v", "error", "-xerror", "-f", "mpegvideo", "-i", $parts.Video)
    foreach ($s in $parts.Sound) { $a += "-f", "ea", "-i", $s }
    $a += "-filter_complex", "${sound}[s];[0:v:0]scale=576:432:flags=bicubic,setsar=1[v]", "-map", "[v]", "-map", "[s]",
          "-c:v", "libx264", "-profile:v", "baseline", "-level:v", "3.1", "-pix_fmt", "yuv420p", "-bf", "0", "-refs", "2",
          "-preset", "fast", "-crf", "18", "-maxrate", "5M", "-bufsize", "5M", "-g", "60",
          "-c:a", "aac", "-b:a", "192k", "-ar", "48000", "-movflags", "+faststart", "-f", "mp4", $target
    $r = Invoke-Tool $exe $a
    if ($r.Code -ne 0) { Stop-With "FFmpeg could not convert it: $($r.Text)" }
    $r = Invoke-Tool $exe @("-nostdin", "-v", "error", "-xerror", "-i", $target, "-f", "null", "-")
    if ($r.Code -ne 0) { Stop-With "the converted video does not play: $($r.Text)" }
    if ((Get-Item -LiteralPath $target).Length -gt $MovieLimit) { Stop-With "the converted video is too large" }
}

# Returns the names that did not work. The game runs without them, so one bad video does not stop the rest.
function Write-Movies([IO.Stream]$f, $files, [string[]]$names, [string]$folder) {
    $exe = Get-Ffmpeg
    $failed = @()
    $work = Join-Path ([IO.Path]::GetTempPath()) ("SSX-Tricky-Vita-" + [Guid]::NewGuid().ToString("N"))
    [void][IO.Directory]::CreateDirectory($work)
    try {
        $i = 0
        foreach ($name in $names) {
            $i++
            Say ("  [{0,2}/{1}] {2}" -f $i, $names.Count, $name)
            $target = Join-Path $folder "$name-vita.mp4"
            try {
                $e = $files | Where-Object { $_.Path -ceq "data/video/$name.mpc" }
                if (-not $e -or $e.Size -gt 256MB) { Stop-With "it is not on the disc image" }
                $parts = Split-Movie (Read-Bytes $f $e.At ([int]$e.Size)) $work
                $made = Join-Path $work "movie.mp4"
                Convert-Movie $exe $parts $made
                # Under another name until it is complete, so that the game never sees half a video.
                Copy-Item -LiteralPath $made -Destination "$target.part" -Force
                Move-Item -LiteralPath "$target.part" -Destination $target -Force
            } catch [System.ApplicationException] {
                Say "          left out: $($_.Exception.Message)" Yellow
                $failed += $name
            } finally {
                Get-ChildItem -LiteralPath $work -File | Remove-Item -Force -ErrorAction SilentlyContinue
            }
        }
    } finally { Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue }
    return ,$failed
}

# ---- Where the files go ----
# A Vita in VitaShell's USB mode is a drive with the folders "app" and "appmeta".
function Find-Vita {
    foreach ($d in [IO.DriveInfo]::GetDrives()) {
        try {
            if ($d.Name -eq "$env:SystemDrive\" -or -not $d.IsReady) { continue }
            $r = $d.RootDirectory.FullName
            if ((Test-Path -LiteralPath "${r}app" -PathType Container) -and ((Test-Path -LiteralPath "${r}appmeta" -PathType Container) -or
                (Test-Path -LiteralPath "${r}data\SSXTricky" -PathType Container))) { $d }
        } catch { }
    }
}

function Select-Target {
    while ($true) {
        $vitas = @(Find-Vita)
        $options = @()
        foreach ($d in $vitas) { $options += "On the Vita: drive {0} ({1} free)" -f $d.Name.TrimEnd("\"), (Format-Size $d.AvailableFreeSpace) }
        $options += "In a folder on this PC, to copy to the Vita later"
        if (-not $vitas.Count) { $options += "On the Vita: connect it first (USB cable, open VitaShell, press Select), then choose this" }
        $n = Ask-Choice "Where should the game files go?" $options
        if ($n -le $vitas.Count) { return [pscustomobject]@{ Folder = $vitas[$n - 1].RootDirectory.FullName + "data\SSXTricky"; Vita = $true } }
        if ($n -eq $vitas.Count + 1) {
            $dialog = New-Object System.Windows.Forms.FolderBrowserDialog
            $dialog.Description = "Choose a folder on this PC. A folder called SSXTricky is made inside it."
            if (Show-Dialog $dialog) { return [pscustomobject]@{ Folder = (Join-Path $dialog.SelectedPath "SSXTricky"); Vita = $false } }
        } elseif (-not @(Find-Vita).Count) {
            Say "No Vita found. In VitaShell, the Select button must be set to USB (press Start there to change it)." Yellow
        }
    }
}

function Test-Space([string]$folder, [long]$needed) {
    try { $drive = New-Object IO.DriveInfo([IO.Path]::GetPathRoot($folder)); $free = [long]$drive.AvailableFreeSpace } catch { return }   # a network folder
    # Files that are about to be replaced give their space back.
    foreach ($e in @(Get-ChildItem -LiteralPath $folder -File -ErrorAction SilentlyContinue)) {
        if ($e.Name -match '^data\.(\d{3}|idx|tmp)$') { $free += $e.Length }
    }
    if ($free -lt $needed) { Stop-With ("Not enough space on {0} {1} needed, {2} free." -f $drive.Name, (Format-Size $needed), (Format-Size $free)) }
}

# ---- The run ----
function Invoke-Main {
    $asked = -not $Out
    Say "SSX Tricky for PS Vita: prepare the game files" White
    Say "You need a disc image (.iso) of your own SSX Tricky disc for the original Xbox, USA release."
    if ($asked) { Add-Type -AssemblyName System.Windows.Forms }
    if (-not $Iso) {
        if (-not $asked) { Stop-With "-Out needs -Iso as well." }
        $dialog = New-Object System.Windows.Forms.OpenFileDialog
        $dialog.Title = "Choose your SSX Tricky disc image"
        $dialog.Filter = "Disc images (*.iso;*.xiso)|*.iso;*.xiso|All files (*.*)|*.*"
        if (-not (Show-Dialog $dialog)) { Stop-With "No disc image chosen." }
        $script:Iso = $dialog.FileName
    }
    if (-not (Test-Path -LiteralPath $Iso -PathType Leaf)) { Stop-With "There is no file $Iso" }
    $source = (Resolve-Path -LiteralPath $Iso).ProviderPath
    Say ""
    Say "Checking $source" Cyan
    $f = New-Object IO.FileStream($source, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read, 65536)
    try {
        $files = Read-Disc $f
        Test-Version $f $files
        Say "  The right version of the game." Green

        $withDvd = [bool]$Dvd
        if ($asked -and -not $NoVideos -and -not $withDvd) {
            $withDvd = (Ask-Choice "Add the DVD content? 44 minutes of bonus videos: making-of, voice actors, promos. You can also add it later." @(
                "No, only the game", ("Yes (about {0} more space, and it takes several minutes longer)" -f (Format-Size $DvdSpace)))) -eq 2
        }
        # The originals of the bonus videos are only of use when nothing is converted.
        $packed = if ($NoVideos) { $files } else { @($files | Where-Object { $DvdContent -cnotcontains $_.Path }) }
        $known = if ($NoVideos) { $KnownSha256 } else { $KnownSha256Lean }
        $total = [long]($packed | Measure-Object Size -Sum).Sum
        $index = New-Index $packed
        $sizes = Get-ChunkSizes $total

        if ($asked) { $target = Select-Target } else {
            $target = [pscustomobject]@{ Folder = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out); Vita = $false }
        }
        $folder = $target.Folder
        $havePack = -not $Force -and (Test-Pack $folder $index $sizes)
        if (-not $havePack -and -not $Force -and -not $NoVideos) {
            # Made by an earlier version of this script, with the original bonus videos in it: just as good.
            $havePack = Test-Pack $folder (New-Index $files) (Get-ChunkSizes ([long]($files | Measure-Object Size -Sum).Sum))
        }
        $todo = @()
        $wanted = if ($withDvd) { $Movies + $DvdMovies } else { $Movies }
        if (-not $NoVideos) { $todo = @($wanted | Where-Object { $Force -or -not (Test-Path -LiteralPath (Join-Path $folder "$_-vita.mp4")) }) }
        $bonus = @($todo | Where-Object { $DvdMovies -ccontains $_ }).Count
        Test-Space $folder ($(if ($havePack) { 0 } else { $total }) + 8MB * ($todo.Count - $bonus) + $DvdSpace * $bonus / $DvdMovies.Count + 32MB)
        [void][IO.Directory]::CreateDirectory($folder)

        Say ""
        Say "Game files -> $folder" Cyan
        if ($havePack) { Say "  Already there." Green } else {
            Write-Pack $f $packed $folder $index $total $known
            # A smaller set than last time can leave a data file over.
            Get-ChildItem -LiteralPath $folder -File | Where-Object { $_.Name -match '^data\.(\d{3})$' -and [int]$Matches[1] -ge $sizes.Count } | Remove-Item -Force
            Say "  Complete, and the same as on the original disc." Green
        }

        $failed = @()
        if (-not $NoVideos) {
            Say ""
            Say $(if ($withDvd) { "Videos (intro, rider clips and DVD content)" } else { "Videos (intro and rider clips)" }) Cyan
            if (-not $todo.Count) { Say "  Already there." Green } else {
                try { $failed = Write-Movies $f $files $todo $folder }
                catch [System.ApplicationException] { Say "  $($_.Exception.Message)" Yellow; $failed = $todo }
                if (-not $failed.Count) { Say "  Converted." Green }
            }
        }
    } finally { $f.Dispose() }

    Say ""
    if ($failed.Count) {
        Say ("The game files are ready, but {0} of {1} videos are missing. The game plays the original intro and rider clips instead, less smoothly, and skips missing DVD content." -f $failed.Count, $wanted.Count) Yellow
        Say "Start this again to try only the missing ones once more." Yellow
    } else { Say "Done." Green }
    if ($target.Vita) {
        Say "Eject the drive in Windows, then press Circle in VitaShell. Now you can start the game." White
    } else {
        Say "Next: copy the files in this folder to ux0:data/SSXTricky/ on the Vita:" White
        Say "  $folder" White
        Say "In VitaShell, press Select for USB (or FTP). Keep the folder called save on the Vita: your saves are in it." White
    }
}

if ($ExecutionContext.SessionState.LanguageMode -ne "FullLanguage") {
    Write-Host "STOPPED: Windows restricts scripts on this PC (Smart App Control, or a rule of your organisation), so this one cannot run here." -ForegroundColor Red
    exit 1
}
try { Invoke-Main; exit 0 }
catch [System.ApplicationException] {
    Say ""; Say "STOPPED: $($_.Exception.Message)" Red
    exit 1
} catch {
    Say ""; Say "STOPPED: $($_.Exception.Message)" Red
    if ($_.Exception.GetBaseException() -is [IO.IOException]) { Say "If the files were going to the Vita: check the cable, then start this again." Red }
    Say ("(prepare.ps1, line {0})" -f $_.InvocationInfo.ScriptLineNumber) DarkGray
    exit 1
}
