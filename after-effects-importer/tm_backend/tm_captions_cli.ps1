<#
.SYNOPSIS
    TraceMotion Dual-Runtime Local AI (NVIDIA Parakeet + Whisper.cpp) & Cloud API Captions Backend
.DESCRIPTION
    Pure Windows PowerShell 5.1 worker invoked detached from Adobe After Effects CC 2020+.
    Handles:
      - action = "download-model" : Provisions sherpa-onnx / whisper-cli / ffmpeg + downloads local model with live progress
      - action = "delete-model"   : Safely deletes local model files from disk (path-traversal guarded)
      - action = "transcribe"     : Extracts 16kHz WAV, runs silencedetect (-30dB, 0.5s), transcribes via Parakeet / Whisper / Cloud API,
                                    and applies 1:1 Recordly phrase segmentation into .captions.json
#>
param(
    [Parameter(Mandatory = $true)]
    [string]$RequestFile
)

$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

function Write-StatusJson {
    param(
        [string]$StatusPath,
        [string]$Status,
        [int]$Progress,
        [string]$Message
    )
    if ([string]::IsNullOrWhiteSpace($StatusPath)) { return }
    $dir = Split-Path -Parent $StatusPath
    if ($dir -and -not (Test-Path -LiteralPath $dir)) {
        New-Item -ItemType Directory -Path $dir -Force | Out-Null
    }
    $obj = [ordered]@{
        status   = $Status
        progress = [Math]::Max(0, [Math]::Min(100, $Progress))
        message  = $Message
        updated  = [DateTime]::UtcNow.ToString("o")
    }
    $json = $obj | ConvertTo-Json -Compress
    $tmp = "$StatusPath.tmp"
    [System.IO.File]::WriteAllText($tmp, $json, [System.Text.UTF8Encoding]::new($false))
    Move-Item -LiteralPath $tmp -Destination $StatusPath -Force
}

function Assert-PathInsideRoot {
    param([string]$CandidatePath, [string]$RootPath)
    $fullRoot = [System.IO.Path]::GetFullPath($RootPath).TrimEnd('\', '/')
    $fullCand = [System.IO.Path]::GetFullPath($CandidatePath).TrimEnd('\', '/')
    if (-not $fullCand.StartsWith($fullRoot + "\", [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Security violation: path '$fullCand' escapes allowed root '$fullRoot'."
    }
    return $fullCand
}

function Download-FileWithProgress {
    param(
        [string]$Url,
        [string]$DestPath,
        [string]$StatusPath,
        [string]$Label,
        [int]$StartPct = 5,
        [int]$EndPct = 90
    )
    $dir = Split-Path -Parent $DestPath
    if ($dir -and -not (Test-Path -LiteralPath $dir)) {
        New-Item -ItemType Directory -Path $dir -Force | Out-Null
    }
    $tmpPath = "$DestPath.download"
    if (Test-Path -LiteralPath $tmpPath) { Remove-Item -LiteralPath $tmpPath -Force }

    $req = [System.Net.HttpWebRequest]::Create($Url)
    $req.Method = "GET"
    $req.AllowAutoRedirect = $true
    $req.UserAgent = "TraceMotion-Studio/2.0"
    $req.Timeout = 60000
    $req.ReadWriteTimeout = 60000

    $resp = $req.GetResponse()
    try {
        $totalBytes = $resp.ContentLength
        $inStream = $resp.GetResponseStream()
        $outStream = [System.IO.File]::Create($tmpPath)
        try {
            $buffer = New-Object byte[] 131072
            [long]$downloaded = 0
            $lastUpdate = [DateTime]::UtcNow
            while (($read = $inStream.Read($buffer, 0, $buffer.Length)) -gt 0) {
                $outStream.Write($buffer, 0, $read)
                $downloaded += $read
                $now = [DateTime]::UtcNow
                if (($now - $lastUpdate).TotalMilliseconds -ge 350) {
                    $lastUpdate = $now
                    $mbDown = [Math]::Round($downloaded / 1048576.0, 1)
                    if ($totalBytes -gt 0) {
                        $mbTot = [Math]::Round($totalBytes / 1048576.0, 1)
                        $frac = [Math]::Min(1.0, [double]$downloaded / [double]$totalBytes)
                        $pct = [int]($StartPct + ($EndPct - $StartPct) * $frac)
                        Write-StatusJson $StatusPath "running" $pct "$Label ($mbDown / $mbTot MB)"
                    } else {
                        Write-StatusJson $StatusPath "running" ([Math]::Min($EndPct - 2, $StartPct + 25)) "$Label ($mbDown MB downloaded)"
                    }
                }
            }
        } finally {
            $outStream.Close()
            $inStream.Close()
        }
    } finally {
        $resp.Close()
    }
    Move-Item -LiteralPath $tmpPath -Destination $DestPath -Force
}

function Find-ExecutableInTree {
    param([string]$RootDir, [string]$ExeName)
    if (-not (Test-Path -LiteralPath $RootDir)) { return $null }
    $hit = Get-ChildItem -LiteralPath $RootDir -Filter $ExeName -Recurse -File -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($hit) { return $hit.FullName }
    return $null
}

function Ensure-FfmpegBinary {
    param([string]$DataRoot, [string]$StatusPath)
    $cmd = Get-Command ffmpeg.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }

    $binDir = Join-Path $DataRoot "bin\ffmpeg"
    $existing = Find-ExecutableInTree $binDir "ffmpeg.exe"
    if ($existing) { return $existing }

    Write-StatusJson $StatusPath "running" 8 "Downloading FFmpeg audio extractor..."
    $zipPath = Join-Path $binDir "ffmpeg-essentials.zip"
    $ffUrl = "https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.zip"
    Download-FileWithProgress -Url $ffUrl -DestPath $zipPath -StatusPath $StatusPath -Label "Downloading FFmpeg" -StartPct 8 -EndPct 22
    Write-StatusJson $StatusPath "running" 23 "Extracting FFmpeg..."
    Expand-Archive -LiteralPath $zipPath -DestinationPath $binDir -Force
    Remove-Item -LiteralPath $zipPath -Force -ErrorAction SilentlyContinue
    $exe = Find-ExecutableInTree $binDir "ffmpeg.exe"
    if (-not $exe) { throw "FFmpeg extraction succeeded but ffmpeg.exe was not found." }
    return $exe
}

function Ensure-SherpaOnnxBinary {
    param([string]$DataRoot, [string]$StatusPath)
    $binDir = Join-Path $DataRoot "bin\sherpa-onnx"
    $existing = Find-ExecutableInTree $binDir "sherpa-onnx-offline.exe"
    if ($existing) { return $existing }

    Write-StatusJson $StatusPath "running" 10 "Provisioning NVIDIA Parakeet CPU runtime (sherpa-onnx)..."
    $archPath = Join-Path $binDir "sherpa-onnx-win-x64.tar.bz2"
    $url = "https://github.com/k2-fsa/sherpa-onnx/releases/download/v1.12.23/sherpa-onnx-v1.12.23-win-x64-shared.tar.bz2"
    Download-FileWithProgress -Url $url -DestPath $archPath -StatusPath $StatusPath -Label "Downloading sherpa-onnx CPU runtime" -StartPct 10 -EndPct 30
    Write-StatusJson $StatusPath "running" 31 "Extracting sherpa-onnx runtime..."
    & tar.exe -xjf $archPath -C $binDir
    if ($LASTEXITCODE -ne 0) { throw "Failed to extract sherpa-onnx archive via tar.exe (exit $LASTEXITCODE)." }
    Remove-Item -LiteralPath $archPath -Force -ErrorAction SilentlyContinue
    $exe = Find-ExecutableInTree $binDir "sherpa-onnx-offline.exe"
    if (-not $exe) { throw "sherpa-onnx-offline.exe was not found after extraction." }
    return $exe
}

function Ensure-WhisperCliBinary {
    param([string]$DataRoot, [string]$StatusPath)
    $binDir = Join-Path $DataRoot "bin\whisper"
    $existing = Find-ExecutableInTree $binDir "whisper-cli.exe"
    if ($existing) { return $existing }

    Write-StatusJson $StatusPath "running" 10 "Provisioning Whisper.cpp v1.8.4 CLI runtime..."
    $zipPath = Join-Path $binDir "whisper-bin-x64.zip"
    $url = "https://github.com/ggml-org/whisper.cpp/releases/download/v1.8.4/whisper-bin-x64.zip"
    Download-FileWithProgress -Url $url -DestPath $zipPath -StatusPath $StatusPath -Label "Downloading whisper-cli v1.8.4" -StartPct 10 -EndPct 30
    Write-StatusJson $StatusPath "running" 31 "Extracting whisper-cli..."
    Expand-Archive -LiteralPath $zipPath -DestinationPath $binDir -Force
    Remove-Item -LiteralPath $zipPath -Force -ErrorAction SilentlyContinue
    $exe = Find-ExecutableInTree $binDir "whisper-cli.exe"
    if (-not $exe) { throw "whisper-cli.exe was not found after extraction." }
    return $exe
}

function Invoke-ActionDownloadModel {
    param($Req)
    $modelsRoot = $Req.modelsRoot
    $dataRoot = $Req.dataRoot
    $statusPath = $Req.statusPath
    if (-not (Test-Path -LiteralPath $modelsRoot)) {
        New-Item -ItemType Directory -Path $modelsRoot -Force | Out-Null
    }
    $targetPath = Assert-PathInsideRoot (Join-Path $modelsRoot $Req.relFolder) $modelsRoot

    if ($Req.runtime -eq "parakeet") {
        Ensure-SherpaOnnxBinary -DataRoot $dataRoot -StatusPath $statusPath | Out-Null
        if ([string]::IsNullOrWhiteSpace($Req.archiveUrl)) { throw "Missing archiveUrl for Parakeet model." }
        $parentDir = Split-Path -Parent $targetPath
        if (-not (Test-Path -LiteralPath $parentDir)) { New-Item -ItemType Directory -Path $parentDir -Force | Out-Null }
        $tmpArchive = Join-Path $parentDir ("$($Req.modelId).tar.bz2")
        Download-FileWithProgress -Url $Req.archiveUrl -DestPath $tmpArchive -StatusPath $statusPath -Label "Downloading $($Req.modelId)" -StartPct 32 -EndPct 88
        Write-StatusJson $statusPath "running" 90 "Extracting ONNX model files..."
        if (Test-Path -LiteralPath $targetPath) { Remove-Item -LiteralPath $targetPath -Recurse -Force }
        New-Item -ItemType Directory -Path $targetPath -Force | Out-Null
        & tar.exe -xjf $tmpArchive -C $targetPath
        if ($LASTEXITCODE -ne 0) { throw "Failed to extract Parakeet archive via tar.exe (exit $LASTEXITCODE)." }
        Remove-Item -LiteralPath $tmpArchive -Force -ErrorAction SilentlyContinue

        # Flatten single nested folder produced by tar.bz2 so tokens.txt & *.onnx sit directly inside $targetPath
        $children = @(Get-ChildItem -LiteralPath $targetPath)
        if ($children.Count -eq 1 -and $children[0].PSIsContainer) {
            $nestedDir = $children[0].FullName
            Get-ChildItem -LiteralPath $nestedDir | ForEach-Object {
                Move-Item -LiteralPath $_.FullName -Destination $targetPath -Force
            }
            Remove-Item -LiteralPath $nestedDir -Recurse -Force -ErrorAction SilentlyContinue
        }
        Write-StatusJson $statusPath "done" 100 "Model $($Req.modelId) ready on disk."
    } elseif ($Req.runtime -eq "whisper") {
        Ensure-WhisperCliBinary -DataRoot $dataRoot -StatusPath $statusPath | Out-Null
        if ([string]::IsNullOrWhiteSpace($Req.downloadUrl)) { throw "Missing downloadUrl for Whisper model." }
        Download-FileWithProgress -Url $Req.downloadUrl -DestPath $targetPath -StatusPath $statusPath -Label "Downloading $($Req.modelId)" -StartPct 32 -EndPct 96
        Write-StatusJson $statusPath "done" 100 "Model $($Req.modelId) ready on disk."
    } else {
        throw "Unsupported local runtime: $($Req.runtime)"
    }
}

function Invoke-ActionDeleteModel {
    param($Req)
    $modelsRoot = $Req.modelsRoot
    $statusPath = $Req.statusPath
    $targetPath = Assert-PathInsideRoot (Join-Path $modelsRoot $Req.relFolder) $modelsRoot
    Write-StatusJson $statusPath "running" 35 "Removing $($Req.modelId) from disk..."
    if (Test-Path -LiteralPath $targetPath) {
        Remove-Item -LiteralPath $targetPath -Recurse -Force
    }
    Write-StatusJson $statusPath "done" 100 "Deleted $($Req.modelId) successfully."
}

function Detect-AudioSilences {
    param([string]$FfmpegExe, [string]$WavPath)
    $silences = New-Object System.Collections.ArrayList
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $FfmpegExe
    $psi.Arguments = "-hide_banner -i `"$WavPath`" -af silencedetect=noise=-30dB:d=0.5 -f null -"
    $psi.RedirectStandardError = $true
    $psi.RedirectStandardOutput = $true
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $proc = [System.Diagnostics.Process]::Start($psi)
    $stderr = $proc.StandardError.ReadToEnd()
    $proc.WaitForExit()

    $curStart = $null
    foreach ($line in ($stderr -split "`r?`n")) {
        if ($line -match "silence_start:\s*([0-9\.]+)") {
            $curStart = [double]$Matches[1] * 1000.0
        } elseif ($line -match "silence_end:\s*([0-9\.]+)" -and $null -ne $curStart) {
            $endMs = [double]$Matches[1] * 1000.0
            [void]$silences.Add([ordered]@{ startMs = [int][Math]::Round($curStart); endMs = [int][Math]::Round($endMs) })
            $curStart = $null
        }
    }
    return ,$silences
}

function Test-SentenceEndWord {
    param([string]$WordText)
    $t = $WordText.Trim()
    if (-not ($t -match '[\.\?!\u2026]["\''\)\]]*$')) { return $false }
    $abbr = @("mr.", "mrs.", "ms.", "dr.", "prof.", "sr.", "jr.", "st.", "vs.", "etc.", "e.g.", "i.e.")
    if ($abbr -contains $t.ToLowerInvariant()) { return $false }
    return $true
}

function Test-SilenceBetween {
    param($Silences, [int]$PrevEndMs, [int]$NextStartMs, [int]$MinSilenceMs = 1500)
    foreach ($s in $Silences) {
        $overlapStart = [Math]::Max($PrevEndMs, $s.startMs)
        $overlapEnd = [Math]::Min($NextStartMs, $s.endMs)
        if (($overlapEnd - $overlapStart) -ge $MinSilenceMs) { return $true }
    }
    return $false
}

function Segment-WordsIntoRecordlyCues {
    param($Words, $Silences)
    $cues = New-Object System.Collections.ArrayList
    if (-not $Words -or $Words.Count -eq 0) { return ,$cues }

    $buf = New-Object System.Collections.ArrayList
    $flushCue = {
        param($Items)
        if ($Items.Count -eq 0) { return }
        $first = $Items[0]
        $last = $Items[$Items.Count - 1]
        $sb = New-Object System.Text.StringBuilder
        $wordObjs = New-Object System.Collections.ArrayList
        for ($i = 0; $i -lt $Items.Count; $i++) {
            $w = $Items[$i]
            $lead = ($i -gt 0 -and ($w.leadingSpace -ne $false))
            if ($lead) { [void]$sb.Append(" ") }
            [void]$sb.Append($w.text)
            [void]$wordObjs.Add([ordered]@{
                text         = [string]$w.text
                startMs      = [int]$w.startMs
                endMs        = [int]$w.endMs
                leadingSpace = [bool]$lead
            })
        }
        $startPad = [Math]::Max(0, [int]$first.startMs - 80)
        $endPad = [int]$last.endMs + 80
        [void]$cues.Add([ordered]@{
            id      = "cue-" + ($cues.Count + 1)
            startMs = $startPad
            endMs   = $endPad
            text    = $sb.ToString().Trim()
            words   = @($wordObjs)
        })
    }

    for ($i = 0; $i -lt $Words.Count; $i++) {
        $w = $Words[$i]
        if ($buf.Count -gt 0) {
            $prev = $buf[$buf.Count - 1]
            $gapMs = [int]$w.startMs - [int]$prev.endMs
            $cueDurMs = [int]$w.endMs - [int]$buf[0].startMs
            $splitSentence = Test-SentenceEndWord $prev.text
            $splitGap = ($gapMs -ge 700)
            $splitSilence = Test-SilenceBetween $Silences $prev.endMs $w.startMs 1500
            $splitCap = ($cueDurMs -ge 12000)
            if ($splitSentence -or $splitGap -or $splitSilence -or $splitCap) {
                & $flushCue $buf
                $buf.Clear()
            }
        }
        [void]$buf.Add($w)
    }
    if ($buf.Count -gt 0) { & $flushCue $buf }

    # Post-pass: merge rapid cues (<800ms) with <=400ms gap up to 2500ms / 80 chars (Recordly segment.ts)
    $merged = New-Object System.Collections.ArrayList
    foreach ($c in $cues) {
        if ($merged.Count -gt 0) {
            $p = $merged[$merged.Count - 1]
            $pDur = $p.endMs - $p.startMs
            $cDur = $c.endMs - $c.startMs
            $gap = $c.startMs - $p.endMs
            $combDur = $c.endMs - $p.startMs
            $combText = ($p.text + " " + $c.text).Trim()
            if (($pDur -lt 800 -or $cDur -lt 800) -and $gap -le 400 -and $combDur -le 2500 -and $combText.Length -le 80) {
                $p.endMs = $c.endMs
                $p.text = $combText
                $cWords = @($c.words)
                if ($cWords.Count -gt 0) { $cWords[0].leadingSpace = $true }
                $p.words = @($p.words) + $cWords
                continue
            }
        }
        [void]$merged.Add($c)
    }

    for ($m = 0; $m -lt $merged.Count; $m++) {
        $merged[$m].id = "cue-" + ($m + 1)
    }
    return ,$merged
}

function Convert-TokensToWords {
    param($Tokens, $Timestamps)
    $words = New-Object System.Collections.ArrayList
    if (-not $Tokens -or $Tokens.Count -eq 0) { return ,$words }
    $curWord = ""
    $curStart = 0
    $curEnd = 0
    for ($i = 0; $i -lt $Tokens.Count; $i++) {
        $tok = [string]$Tokens[$i]
        $tMs = if ($Timestamps -and $i -lt $Timestamps.Count) { [int][Math]::Round([double]$Timestamps[$i] * 1000.0) } else { $curEnd }
        $nextMs = if ($Timestamps -and ($i + 1) -lt $Timestamps.Count) { [int][Math]::Round([double]$Timestamps[$i + 1] * 1000.0) } else { $tMs + 160 }
        $startsWord = ($tok.StartsWith(" ") -or $tok.StartsWith([char]0x2581))
        $cleanTok = $tok.Replace([char]0x2581, " ").Trim()
        if ([string]::IsNullOrEmpty($cleanTok)) { continue }

        if ($startsWord -and $curWord.Length -gt 0) {
            [void]$words.Add([ordered]@{ text = $curWord; startMs = $curStart; endMs = [Math]::Max($curStart + 40, $curEnd); leadingSpace = ($words.Count -gt 0) })
            $curWord = $cleanTok
            $curStart = $tMs
            $curEnd = $nextMs
        } else {
            if ($curWord.Length -eq 0) { $curStart = $tMs }
            $curWord += $cleanTok
            $curEnd = $nextMs
        }
    }
    if ($curWord.Length -gt 0) {
        [void]$words.Add([ordered]@{ text = $curWord; startMs = $curStart; endMs = [Math]::Max($curStart + 40, $curEnd); leadingSpace = ($words.Count -gt 0) })
    }
    return ,$words
}

function Run-LocalParakeet {
    param($Req, [string]$WavPath, [string]$StatusPath)
    $exe = Ensure-SherpaOnnxBinary -DataRoot $Req.dataRoot -StatusPath $StatusPath
    $modelDir = Assert-PathInsideRoot (Join-Path $Req.modelsRoot $Req.relFolder) $Req.modelsRoot
    $tokens = Get-ChildItem -LiteralPath $modelDir -Filter "tokens.txt" -File | Select-Object -First 1
    if (-not $tokens) { throw "tokens.txt not found in Parakeet model folder: $modelDir" }

    $threads = [Math]::Max(2, [Math]::Min(8, [Environment]::ProcessorCount))
    $argList = @("--tokens=$($tokens.FullName)", "--num-threads=$threads")

    if ($Req.modelType -eq "nemo_ctc" -or $Req.modelType -eq "nemo-ctc") {
        $ctc = Get-ChildItem -LiteralPath $modelDir -Filter "*.onnx" -File | Select-Object -First 1
        if (-not $ctc) { throw "ONNX CTC model not found in $modelDir" }
        $argList += "--nemo-ctc-model=$($ctc.FullName)"
    } else {
        $enc = Get-ChildItem -LiteralPath $modelDir -Filter "encoder*.onnx" -File | Select-Object -First 1
        $dec = Get-ChildItem -LiteralPath $modelDir -Filter "decoder*.onnx" -File | Select-Object -First 1
        $joi = Get-ChildItem -LiteralPath $modelDir -Filter "joiner*.onnx" -File | Select-Object -First 1
        if (-not $enc -or -not $dec -or -not $joi) { throw "Incomplete Parakeet transducer ONNX files in $modelDir" }
        $argList += "--encoder=$($enc.FullName)"
        $argList += "--decoder=$($dec.FullName)"
        $argList += "--joiner=$($joi.FullName)"
        $argList += "--model-type=nemo_transducer"
    }
    $argList += $WavPath

    Write-StatusJson $StatusPath "running" 55 "Running NVIDIA Parakeet CPU transcription..."
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $exe
    $psi.Arguments = ($argList | ForEach-Object { "`"$_`"" }) -join " "
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $proc = [System.Diagnostics.Process]::Start($psi)
    $stdout = $proc.StandardOutput.ReadToEnd()
    $stderr = $proc.StandardError.ReadToEnd()
    $proc.WaitForExit()
    if ($proc.ExitCode -ne 0) { throw "sherpa-onnx-offline failed (exit $($proc.ExitCode)): $stderr" }

    $combined = $stdout + "`n" + $stderr
    $jsonMatch = [regex]::Match($combined, '\{[\s\S]*"text"[\s\S]*\}')
    if (-not $jsonMatch.Success) { throw "Could not parse sherpa-onnx JSON output." }
    $parsed = $jsonMatch.Value | ConvertFrom-Json
    if ($parsed.tokens -and $parsed.timestamps) {
        return Convert-TokensToWords -Tokens $parsed.tokens -Timestamps $parsed.timestamps
    }
    $fallbackWords = New-Object System.Collections.ArrayList
    $parts = ([string]$parsed.text).Trim() -split "\s+"
    $cursor = 0
    foreach ($p in $parts) {
        if ([string]::IsNullOrWhiteSpace($p)) { continue }
        [void]$fallbackWords.Add([ordered]@{ text = $p; startMs = $cursor; endMs = $cursor + 320; leadingSpace = ($fallbackWords.Count -gt 0) })
        $cursor += 350
    }
    return ,$fallbackWords
}

function Run-LocalWhisper {
    param($Req, [string]$WavPath, [string]$StatusPath)
    $exe = Ensure-WhisperCliBinary -DataRoot $Req.dataRoot -StatusPath $StatusPath
    $modelFile = Assert-PathInsideRoot (Join-Path $Req.modelsRoot $Req.relFolder) $Req.modelsRoot
    if (-not (Test-Path -LiteralPath $modelFile)) { throw "Whisper model not found: $modelFile" }

    $outBase = "$WavPath.whisper"
    $langArg = if ($Req.language -and $Req.language -ne "auto") { "-l $($Req.language)" } else { "-l auto" }
    $threads = [Math]::Max(2, [Math]::Min(8, [Environment]::ProcessorCount))

    Write-StatusJson $StatusPath "running" 55 "Running Whisper.cpp transcription..."
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $exe
    $psi.Arguments = "-m `"$modelFile`" -f `"$WavPath`" -of `"$outBase`" -ojf -osrt -np -mc 0 -t $threads $langArg"
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $proc = [System.Diagnostics.Process]::Start($psi)
    $stderr = $proc.StandardError.ReadToEnd()
    $proc.WaitForExit()
    if ($proc.ExitCode -ne 0) { throw "whisper-cli failed (exit $($proc.ExitCode)): $stderr" }

    $jsonPath = "$outBase.json"
    if (-not (Test-Path -LiteralPath $jsonPath)) { throw "whisper-cli did not produce expected JSON output: $jsonPath" }
    $data = Get-Content -LiteralPath $jsonPath -Raw -Encoding UTF8 | ConvertFrom-Json
    $words = New-Object System.Collections.ArrayList

    foreach ($seg in @($data.transcription)) {
        if ($seg.tokens) {
            $curW = ""
            $curS = 0
            $curE = 0
            foreach ($tok in @($seg.tokens)) {
                $txt = [string]$tok.text
                if ($txt -match '^\[.*\]$') { continue }
                $sMs = if ($tok.offsets) { [int]$tok.offsets.from } else { [int]$seg.offsets.from }
                $eMs = if ($tok.offsets) { [int]$tok.offsets.to } else { [int]$seg.offsets.to }
                $starts = $txt.StartsWith(" ")
                $clean = $txt.Trim()
                if ([string]::IsNullOrEmpty($clean)) { continue }
                if ($starts -and $curW.Length -gt 0) {
                    [void]$words.Add([ordered]@{ text = $curW; startMs = $curS; endMs = [Math]::Max($curS + 40, $curE); leadingSpace = ($words.Count -gt 0) })
                    $curW = $clean; $curS = $sMs; $curE = $eMs
                } else {
                    if ($curW.Length -eq 0) { $curS = $sMs }
                    $curW += $clean; $curE = $eMs
                }
            }
            if ($curW.Length -gt 0) {
                [void]$words.Add([ordered]@{ text = $curW; startMs = $curS; endMs = [Math]::Max($curS + 40, $curE); leadingSpace = ($words.Count -gt 0) })
            }
        }
    }
    return ,$words
}

function Run-CloudTranscription {
    param($Req, [string]$WavPath, [string]$StatusPath)
    Add-Type -AssemblyName System.Net.Http
    $provider = [string]$Req.cloudProvider
    $url = [string]$Req.cloudUrl
    $model = [string]$Req.cloudModel
    $apiKey = [string]$Req.apiKey

    Write-StatusJson $StatusPath "running" 55 "Uploading audio to Cloud API ($provider)..."
    $client = New-Object System.Net.Http.HttpClient
    $client.Timeout = [TimeSpan]::FromMinutes(5)

    try {
        if ($provider -eq "gemini") {
            $b64 = [Convert]::ToBase64String([System.IO.File]::ReadAllBytes($WavPath))
            $endpoint = if ($url -match "key=") { $url } else { "$url/${model}:generateContent?key=$apiKey" }
            $promptText = "Transcribe this audio accurately with word-level timestamps in milliseconds. Respond ONLY with valid JSON: {`"words`":[{`"text`":`"Hello`",`"startMs`":100,`"endMs`":420}]}"
            $bodyObj = @{
                contents = @(@{
                    parts = @(
                        @{ text = $promptText },
                        @{ inline_data = @{ mime_type = "audio/wav"; data = $b64 } }
                    )
                })
                generationConfig = @{ responseMimeType = "application/json" }
            }
            $jsonBody = $bodyObj | ConvertTo-Json -Depth 8 -Compress
            $content = New-Object System.Net.Http.StringContent($jsonBody, [System.Text.Encoding]::UTF8, "application/json")
            $resp = $client.PostAsync($endpoint, $content).GetAwaiter().GetResult()
            $respText = $resp.Content.ReadAsStringAsync().GetAwaiter().GetResult()
            if (-not $resp.IsSuccessStatusCode) { throw "Gemini API error ($([int]$resp.StatusCode)): $respText" }
            $envObj = $respText | ConvertFrom-Json
            $rawJson = $envObj.candidates[0].content.parts[0].text
            $parsed = $rawJson | ConvertFrom-Json
            $words = New-Object System.Collections.ArrayList
            foreach ($w in @($parsed.words)) {
                [void]$words.Add([ordered]@{ text = [string]$w.text; startMs = [int]$w.startMs; endMs = [int]$w.endMs; leadingSpace = ($words.Count -gt 0) })
            }
            return ,$words
        } else {
            # OpenAI / Groq / NVIDIA NIM / Custom OpenAI-compatible multipart/form-data
            $client.DefaultRequestHeaders.Authorization = New-Object System.Net.Http.Headers.AuthenticationHeaderValue("Bearer", $apiKey)
            $form = New-Object System.Net.Http.MultipartFormDataContent
            $fileBytes = [System.IO.File]::ReadAllBytes($WavPath)
            $fileContent = New-Object System.Net.Http.ByteArrayContent(,$fileBytes)
            $fileContent.Headers.ContentType = [System.Net.Http.Headers.MediaTypeHeaderValue]::Parse("audio/wav")
            $form.Add($fileContent, "file", "audio.wav")
            $form.Add((New-Object System.Net.Http.StringContent($model)), "model")
            $form.Add((New-Object System.Net.Http.StringContent("verbose_json")), "response_format")
            $form.Add((New-Object System.Net.Http.StringContent("word")), "timestamp_granularities[]")
            $form.Add((New-Object System.Net.Http.StringContent("segment")), "timestamp_granularities[]")
            if ($Req.language -and $Req.language -ne "auto") {
                $form.Add((New-Object System.Net.Http.StringContent([string]$Req.language)), "language")
            }

            $resp = $client.PostAsync($url, $form).GetAwaiter().GetResult()
            $respText = $resp.Content.ReadAsStringAsync().GetAwaiter().GetResult()
            if (-not $resp.IsSuccessStatusCode) { throw "Cloud STT API error ($([int]$resp.StatusCode)): $respText" }
            $parsed = $respText | ConvertFrom-Json
            $words = New-Object System.Collections.ArrayList

            if ($parsed.words -and $parsed.words.Count -gt 0) {
                foreach ($w in @($parsed.words)) {
                    $sMs = [int][Math]::Round([double]$w.start * 1000.0)
                    $eMs = [int][Math]::Round([double]$w.end * 1000.0)
                    $txt = ([string]$w.word).Trim()
                    if ([string]::IsNullOrEmpty($txt)) { continue }
                    [void]$words.Add([ordered]@{ text = $txt; startMs = $sMs; endMs = [Math]::Max($sMs + 40, $eMs); leadingSpace = ($words.Count -gt 0) })
                }
            } elseif ($parsed.segments) {
                foreach ($seg in @($parsed.segments)) {
                    $sMs = [int][Math]::Round([double]$seg.start * 1000.0)
                    $eMs = [int][Math]::Round([double]$seg.end * 1000.0)
                    $parts = ([string]$seg.text).Trim() -split "\s+"
                    $step = [Math]::Max(40, [int](($eMs - $sMs) / [Math]::Max(1, $parts.Count)))
                    for ($pi = 0; $pi -lt $parts.Count; $pi++) {
                        if ([string]::IsNullOrWhiteSpace($parts[$pi])) { continue }
                        [void]$words.Add([ordered]@{ text = $parts[$pi]; startMs = $sMs + $pi * $step; endMs = [Math]::Min($eMs, $sMs + ($pi + 1) * $step); leadingSpace = ($words.Count -gt 0) })
                    }
                }
            }
            return ,$words
        }
    } finally {
        $client.Dispose()
    }
}

function Invoke-ActionTranscribe {
    param($Req)
    $statusPath = $Req.statusPath
    $videoPath = $Req.videoPath
    if (-not (Test-Path -LiteralPath $videoPath)) { throw "Video file does not exist: $videoPath" }

    $ffmpeg = Ensure-FfmpegBinary -DataRoot $Req.dataRoot -StatusPath $statusPath
    $tmpDir = Join-Path $Req.dataRoot "tmp"
    if (-not (Test-Path -LiteralPath $tmpDir)) { New-Item -ItemType Directory -Path $tmpDir -Force | Out-Null }
    $wavPath = Join-Path $tmpDir ("audio_" + [Guid]::NewGuid().ToString("N") + ".wav")

    try {
        Write-StatusJson $statusPath "running" 28 "Extracting 16kHz mono WAV audio..."
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $ffmpeg
        $psi.Arguments = "-y -hide_banner -loglevel error -i `"$videoPath`" -vn -ac 1 -ar 16000 -c:a pcm_s16le `"$wavPath`""
        $psi.RedirectStandardError = $true
        $psi.UseShellExecute = $false
        $psi.CreateNoWindow = $true
        $p = [System.Diagnostics.Process]::Start($psi)
        $ffErr = $p.StandardError.ReadToEnd()
        $p.WaitForExit()
        if ($p.ExitCode -ne 0 -or -not (Test-Path -LiteralPath $wavPath)) {
            throw "Failed to extract audio from video (does the video have an audio track?): $ffErr"
        }

        Write-StatusJson $statusPath "running" 40 "Detecting speech silences (Recordly -30dB / 0.5s)..."
        $silences = Detect-AudioSilences -FfmpegExe $ffmpeg -WavPath $wavPath

        $words = $null
        if ($Req.runtime -eq "parakeet") {
            $words = Run-LocalParakeet -Req $Req -WavPath $wavPath -StatusPath $statusPath
        } elseif ($Req.runtime -eq "whisper") {
            $words = Run-LocalWhisper -Req $Req -WavPath $wavPath -StatusPath $statusPath
        } elseif ($Req.runtime -eq "cloud") {
            $words = Run-CloudTranscription -Req $Req -WavPath $wavPath -StatusPath $statusPath
        } else {
            throw "Unknown transcription runtime: $($Req.runtime)"
        }

        Write-StatusJson $statusPath "running" 86 "Segmenting words into Recordly caption phrases..."
        $cues = Segment-WordsIntoRecordlyCues -Words $words -Silences $silences

        $outObj = [ordered]@{
            version  = 1
            engine   = [string]$Req.runtime
            model    = if ($Req.runtime -eq "cloud") { [string]$Req.cloudModel } else { [string]$Req.modelId }
            language = [string]$Req.language
            cues     = @($cues)
        }
        $outJson = $outObj | ConvertTo-Json -Depth 10
        [System.IO.File]::WriteAllText($Req.outputJsonPath, $outJson, [System.Text.UTF8Encoding]::new($false))
        Write-StatusJson $statusPath "done" 100 "Generated $($cues.Count) synced caption cues."
    } finally {
        if (Test-Path -LiteralPath $wavPath) { Remove-Item -LiteralPath $wavPath -Force -ErrorAction SilentlyContinue }
        Get-ChildItem -LiteralPath $tmpDir -Filter ("$([System.IO.Path]::GetFileName($wavPath)).whisper*") -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
    }
}

# Main Entrypoint
$reqData = $null
try {
    if (-not (Test-Path -LiteralPath $RequestFile)) { throw "Request file not found: $RequestFile" }
    $reqData = Get-Content -LiteralPath $RequestFile -Raw -Encoding UTF8 | ConvertFrom-Json
    switch ($reqData.action) {
        "download-model" { Invoke-ActionDownloadModel -Req $reqData }
        "delete-model"   { Invoke-ActionDeleteModel -Req $reqData }
        "transcribe"     { Invoke-ActionTranscribe -Req $reqData }
        default          { throw "Unsupported action: $($reqData.action)" }
    }
} catch {
    $errMsg = $_.Exception.Message
    if ($reqData -and $reqData.statusPath) {
        Write-StatusJson $reqData.statusPath "error" 0 $errMsg
    }
    exit 1
}
