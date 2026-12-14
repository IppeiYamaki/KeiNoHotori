<#
Package-Release.ps1: Release をビルドし、配る物だけを Build/Package/<kGameName>_<kGameVersion>/ に集めて確かめ、zip にする（FW12-AST-002。8i）。

使い方（Windows PowerShell 5.1。どのフォルダからでもよい）:
  powershell -NoProfile -ExecutionPolicy Bypass -File Tools\Package\Package-Release.ps1 [-SkipBuild] [-AllowDirty] [-OutputRoot <フォルダ>]
  powershell -NoProfile -ExecutionPolicy Bypass -File Tools\Package\Package-Release.ps1 -CheckFolder <集めたフォルダ>
  エクスプローラーからは、同じフォルダの Package-Release.cmd をダブルクリックする。
  -SkipBuild    ビルドせず、今の Build/x64/Release の出力を使う（ほかの道具でビルドした後など。出力が今のコミットのビルドかは確かめない。
                README.txt の版の印は HEAD のままなので、ソースを直した後は付けない）
  -AllowDirty   追跡しているファイルに直しがあっても作る（版の印に +dirty を付ける。試しに配るときだけ）
  -CheckFolder  集めた後の確かめ（入れない物、要る物、exe と隣の DLL が読む DLL）だけを、そのフォルダに回す
  -OutputRoot   集める先と zip を置くフォルダ（既定はリポジトリの Build/Package）。その下の <名前>_<版>/ と <名前>_<版>.zip は、消して作り直す

手順: 作業ツリーの確かめ → NOTICES の抜けの確かめ（使う方の Notices.txt）→ Release のビルド（/p:CI=true。警告もエラー）
      → 集める（資産は git が追跡しているファイルから）→ 確かめ → zip（中の区切りは /）→ 中身の一覧。
止まるときは「!!」の行に理由を出し、終わりのコード 1 で終わる。名前と版は Source/Game/GameVersion.h から読む。
README.txt と NOTICES.txt の雛形は、ゲームが Source/Game/Package/ReadMe.txt と Source/Game/Package/Notices.txt を持っていれば、それを使う（1 本ずつ選び、
無い方は Tools/Package/ の物。Tools/Package/ は Engine の写しなので、ゲームはそこを直さずに、自分の文を置く。2026-11-28。9g5 の問 3）。
NOTICES の抜けの確かめも、使う方の Notices.txt に当てる（ゲームの Notices.txt にも、外部のライブラリの項目を残す）。
#>
[CmdletBinding()]
param(
    [switch]$SkipBuild,
    [switch]$AllowDirty,
    [string]$CheckFolder = '',
    [string]$OutputRoot = ''
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$script:RepoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..')).TrimEnd('\')
$script:Utf8 = New-Object System.Text.UTF8Encoding($false)
$script:Utf8Bom = New-Object System.Text.UTF8Encoding($true)
$script:Utf8Strict = New-Object System.Text.UTF8Encoding($false, $true)

function Write-Step([string]$Text) {
    Write-Host ''
    Write-Host "== $Text"
}

# 理由を「!!」の行に出して止まる。最後の catch で終わりのコード 1 にする（finally で画面の文字コードを戻すため、途中で exit を使わない）
function Stop-Package([string[]]$Lines) {
    foreach ($line in $Lines) {
        Write-Host "!! $line"
    }
    throw [System.OperationCanceledException]::new('Package-Release stopped')
}

# Windows の決まりで、1 つの引数をコマンドラインの字に包む（空白と " を含む物だけ " で囲む）
function ConvertTo-ArgumentString([string]$Argument) {
    if ($Argument.Length -gt 0 -and $Argument -notmatch '[\s"]') {
        return $Argument
    }
    $builder = New-Object System.Text.StringBuilder
    [void]$builder.Append('"')
    $backslashes = 0
    foreach ($c in $Argument.ToCharArray()) {
        if ($c -eq [char]'\') {
            $backslashes++
            continue
        }
        if ($c -eq [char]'"') {
            [void]$builder.Append([char]'\', $backslashes * 2 + 1)
        } elseif ($backslashes -gt 0) {
            [void]$builder.Append([char]'\', $backslashes)
        }
        [void]$builder.Append($c)
        $backslashes = 0
    }
    if ($backslashes -gt 0) {
        [void]$builder.Append([char]'\', $backslashes * 2)
    }
    [void]$builder.Append('"')
    return $builder.ToString()
}

# 外の道具を回し、出力を UTF-8 で読む（画面の文字コードによらない）。許した終わりのコードでなければ止まる
function Invoke-Tool {
    param(
        [Parameter(Mandatory = $true)][string]$FilePath,
        [string[]]$Arguments = @(),
        [int[]]$AllowedExitCodes = @(0),
        [switch]$AllowAnyExitCode
    )
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $FilePath
    $info.Arguments = (@($Arguments | ForEach-Object { ConvertTo-ArgumentString $_ })) -join ' '
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.StandardOutputEncoding = $script:Utf8
    $info.StandardErrorEncoding = $script:Utf8
    $info.WorkingDirectory = $script:RepoRoot
    try {
        $process = [System.Diagnostics.Process]::Start($info)
    } catch {
        Stop-Package @("$FilePath を起動できない: $($_.Exception.Message)")
    }
    $errorTask = $process.StandardError.ReadToEndAsync()
    $output = $process.StandardOutput.ReadToEnd()
    $process.WaitForExit()
    $errorText = $errorTask.Result
    $exitCode = $process.ExitCode
    $process.Dispose()
    if (-not $AllowAnyExitCode -and $AllowedExitCodes -notcontains $exitCode) {
        $lines = @("$([System.IO.Path]::GetFileName($FilePath)) $($Arguments -join ' ') が失敗した（終わりのコード $exitCode）")
        $lines += @(($errorText + "`n" + $output) -split "`r?`n" | Where-Object { $_ -ne '' } | Select-Object -First 20 | ForEach-Object { "  $_" })
        Stop-Package $lines
    }
    return [pscustomobject]@{
        ExitCode = $exitCode
        Lines    = @($output -split "`r?`n" | Where-Object { $_ -ne '' })
    }
}

function Invoke-Git([string[]]$Arguments, [int[]]$AllowedExitCodes = @(0)) {
    return Invoke-Tool -FilePath 'git' -Arguments (@('-C', $script:RepoRoot, '-c', 'core.quotepath=false') + $Arguments) -AllowedExitCodes $AllowedExitCodes
}

function Resolve-UserPath([string]$Path) {
    return [System.IO.Path]::GetFullPath($PSCmdlet.GetUnresolvedProviderPathFromPSPath($Path)).TrimEnd('\')
}

function Get-RelativePath([string]$Root, [string]$FullName) {
    if (-not $FullName.StartsWith($Root + '\', [System.StringComparison]::OrdinalIgnoreCase)) {
        Stop-Package @("パスがフォルダの下に無い（パスの書き方の違い。名前の終わりの . など）: $FullName（フォルダ $Root）")
    }
    return $FullName.Substring($Root.Length + 1) -replace '\\', '/'
}

# 文書を UTF-8 として読む（BOM があればそれに従う）。UTF-8 で読めないバイトがあれば止まる（化けた物を配らない）
function Read-TextFile([string]$Path) {
    try {
        return [System.IO.File]::ReadAllText($Path, $script:Utf8Strict)
    } catch {
        $exception = $_.Exception
        while ($null -ne $exception) {
            if ($exception -is [System.Text.DecoderFallbackException]) {
                Stop-Package @("UTF-8 として読めない（UTF-8 で保存し直す）: $Path")
            }
            $exception = $exception.InnerException
        }
        throw
    }
}

function Read-TextLines([string]$Path) {
    return @((Read-TextFile $Path) -split "`r?`n")
}

# Source/Game/GameVersion.h の kGameName、kGameTitle、kGameVersion を読む
function Read-GameInfo {
    $path = Join-Path $script:RepoRoot 'Source\Game\GameVersion.h'
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        Stop-Package @('Source/Game/GameVersion.h が無い（ゲームの名前と版を書く所）')
    }
    $text = Read-TextFile $path
    $values = @{}
    foreach ($key in @('kGameName', 'kGameTitle', 'kGameVersion')) {
        # 行の頭から読む（// で始まる行には当たらない）。同じ名前の行は 1 つだけにする
        $found = [regex]::Matches($text, '(?m)^[ \t]*inline\s+constexpr\s+wchar_t\s+' + $key + '\[\]\s*=\s*L"([^"\\]*)"\s*;')
        if ($found.Count -ne 1) {
            Stop-Package @("GameVersion.h に、行の頭から書いた $key の行（inline constexpr wchar_t $key[] = L""…"";。\ と "" を含まない字）がちょうど 1 つでない（$($found.Count) 個）")
        }
        $values[$key] = $found[0].Groups[1].Value
    }
    foreach ($key in @('kGameName', 'kGameVersion')) {
        if ($values[$key] -cnotmatch '^[A-Za-z0-9_-](?:[A-Za-z0-9_.-]*[A-Za-z0-9_-])?$') {
            Stop-Package @("GameVersion.h の $key（$($values[$key])）は、ファイルの名前に使えない（英数字と _ - . だけ。. で始めず、. で終えない）")
        }
    }
    if ($values['kGameTitle'].Trim().Length -eq 0) {
        Stop-Package @('GameVersion.h の kGameTitle が空')
    }
    return $values
}

# 作業ツリー: Assets の追跡していないファイルがあれば止める。追跡しているファイルの直しは -AllowDirty で通す。直しがあれば true
function Test-WorkTree {
    $untracked = @((Invoke-Git @('ls-files', '--others', '--exclude-standard', '--', 'Assets')).Lines)
    if ($untracked.Count -gt 0) {
        Stop-Package (@('Assets に、追跡していない（無視もされていない）ファイルがある。配る物は git が追跡しているファイルから作るので、git add するか消す:') + @($untracked | ForEach-Object { "  $_" }))
    }
    $changes = @((Invoke-Git @('status', '--porcelain', '--untracked-files=no')).Lines)
    if ($changes.Count -eq 0) {
        return $false
    }
    if (-not $AllowDirty) {
        Stop-Package (@("追跡しているファイルに直しがある（$($changes.Count) 個）。コミットしてから回すか、試しに配るときだけ -AllowDirty を付ける:") + @($changes | Select-Object -First 20 | ForEach-Object { "  $_" }))
    }
    Write-Host "直しのある作業ツリーから作る（-AllowDirty。$($changes.Count) 個。版の印に +dirty を付ける）"
    return $true
}

# README.txt と NOTICES.txt の雛形の場所: ゲームの Source/Game/Package/<名前> があれば、それを使う。無ければ Tools/Package/<名前>（Engine の写しの見本）
function Get-PackageTemplate([string]$Name) {
    $gamePath = Join-Path $script:RepoRoot "Source\Game\Package\$Name"
    if (Test-Path -LiteralPath $gamePath -PathType Leaf) {
        return @{ Path = $gamePath; Shown = "Source/Game/Package/$Name" }
    }
    $toolPath = Join-Path $script:RepoRoot "Tools\Package\$Name"
    if (-not (Test-Path -LiteralPath $toolPath -PathType Leaf)) {
        Stop-Package @("$Name が無い（Source/Game/Package/$Name か Tools/Package/$Name に置く）")
    }
    return @{ Path = $toolPath; Shown = "Tools/Package/$Name" }
}

# NOTICES の抜け: Source/ThirdParty のフォルダの全部が、使う方の Notices.txt の「対象:」「# Release に入らない:」のどちらか 1 つにあること
function Test-Notices {
    $template = Get-PackageTemplate 'Notices.txt'
    $noticesPath = $template.Path
    $script:NoticesShown = $template.Shown
    $comparer = [System.StringComparer]::OrdinalIgnoreCase
    $targets = New-Object 'System.Collections.Generic.HashSet[string]' ($comparer)
    $excluded = New-Object 'System.Collections.Generic.HashSet[string]' ($comparer)
    foreach ($line in (Read-TextLines $noticesPath)) {
        if ($line -match '^対象: (.+)$') {
            [void]$targets.Add($Matches[1].Trim())
        } elseif ($line -match '^# Release に入らない: (.+)$') {
            [void]$excluded.Add($Matches[1].Trim())
        }
    }
    $expected = New-Object 'System.Collections.Generic.HashSet[string]' ($comparer)
    foreach ($directory in @(Get-ChildItem -LiteralPath (Join-Path $script:RepoRoot 'Source\ThirdParty') -Directory)) {
        [void]$expected.Add("Source/ThirdParty/$($directory.Name)")
    }
    $problems = New-Object 'System.Collections.Generic.List[string]'
    foreach ($path in @($expected | Sort-Object)) {
        $places = 0
        foreach ($set in @($targets, $excluded)) {
            if ($set.Contains($path)) {
                $places++
            }
        }
        if ($places -eq 0) {
            $problems.Add("NOTICES に無い: $path（$($script:NoticesShown) に項目と「対象: $path」の行を足す。Release に入らない物なら「# Release に入らない: $path」）")
        } elseif ($places -gt 1) {
            $problems.Add("「対象:」と「# Release に入らない:」の両方にある: $path")
        }
    }
    foreach ($path in @(@($targets) + @($excluded) | Sort-Object -Unique)) {
        if (-not $expected.Contains($path)) {
            $problems.Add("$($script:NoticesShown) にあるが、Source/ThirdParty のフォルダではない: $path（消したか名前を替えたなら、その行も消す）")
        }
    }
    if ($problems.Count -gt 0) {
        Stop-Package (@('NOTICES の抜け（FW12-AST-002）:') + @($problems | ForEach-Object { "  $_" }))
    }
    Write-Host "NOTICES: 外部のライブラリ $($expected.Count) 個が、全部 $($script:NoticesShown) にある（対象 $($targets.Count)、Release に入らない $($excluded.Count)）"
}

# C++ の道具の入った Visual Studio のフォルダ
function Find-VisualStudio {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $vswhere -PathType Leaf)) {
        Stop-Package @("vswhere.exe が無い（Visual Studio と C++ の道具が要る）: $vswhere")
    }
    $result = Invoke-Tool -FilePath $vswhere -Arguments @('-latest', '-prerelease', '-utf8', '-products', '*', '-requires', 'Microsoft.Component.MSBuild', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', '-property', 'installationPath')
    $roots = @($result.Lines)
    if ($roots.Count -eq 0) {
        Stop-Package @('C++ の道具の入った Visual Studio が見つからない（vswhere）')
    }
    return $roots[0].Trim()
}

function Find-Dumpbin([string]$VisualStudioRoot) {
    $toolsRoot = Join-Path $VisualStudioRoot 'VC\Tools\MSVC'
    $versions = @(Get-ChildItem -LiteralPath $toolsRoot -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -match '^\d+(\.\d+)+$' } | Sort-Object { [version]$_.Name } -Descending)
    foreach ($version in $versions) {
        $path = Join-Path $version.FullName 'bin\Hostx64\x64\dumpbin.exe'
        if (Test-Path -LiteralPath $path -PathType Leaf) {
            return $path
        }
    }
    Stop-Package @("dumpbin.exe が見つからない（exe が読む DLL を見るのに使う）: $toolsRoot")
}

# exe か DLL が読む DLL の名前（dumpbin /dependents。遅れて読む物も含む）
# -AllowFailure なら、dumpbin が読めない（壊れている、PE でない）ときに $null を返す（止めない）
function Get-Imports([string]$Dumpbin, [string]$BinaryPath, [switch]$AllowFailure) {
    $result = Invoke-Tool -FilePath $Dumpbin -Arguments @('/nologo', '/dependents', $BinaryPath) -AllowAnyExitCode:$AllowFailure
    $dlls = @($result.Lines | ForEach-Object { $_.Trim() } | Where-Object { $_ -match '^[^\s]+\.dll$' })
    if ($AllowFailure -and ($result.ExitCode -ne 0 -or $dlls.Count -eq 0)) {
        return $null
    }
    if ($dlls.Count -eq 0) {
        Stop-Package @("dumpbin の出力から、読む DLL を 1 つも読めない: $BinaryPath")
    }
    return $dlls
}

function Get-System32 {
    if ([Environment]::Is64BitOperatingSystem -and -not [Environment]::Is64BitProcess) {
        return Join-Path $env:SystemRoot 'Sysnative'
    }
    return Join-Path $env:SystemRoot 'System32'
}

# 集めたフォルダの確かめ（入れない物、要る物、exe が読む DLL）。1 つでも当たれば全部を並べて止まる
function Test-PackageFolder([string]$Folder, [string]$Dumpbin) {
    if (-not (Test-Path -LiteralPath $Folder -PathType Container)) {
        Stop-Package @("フォルダが無い: $Folder")
    }
    $problems = New-Object 'System.Collections.Generic.List[string]'
    # .obj はこの表に入れない（OBJ のモデルの資産と同じ拡張子。ビルドの途中の .obj は、決まった物だけを写すので配る物に入らない）
    $forbiddenExtensions = @('.pdb', '.ilk', '.exp', '.lib', '.iobj', '.ipdb', '.hlsl', '.hlsli', '.md', '.log')
    $forbiddenNames = @('dxcompiler.dll', 'dxil.dll', 'imgui.ini', 'settings.json')
    foreach ($item in @(Get-ChildItem -LiteralPath $Folder -Recurse -Force | Sort-Object FullName)) {
        $relative = Get-RelativePath $Folder $item.FullName
        if ($relative -like 'Assets/Private' -or $relative -like 'Assets/Private/*') {
            $problems.Add("入れない物: $relative（再配布できない素材。FW12-AST-001）")
        } elseif ($relative -like 'EngineAssets/Editor' -or $relative -like 'EngineAssets/Editor/*') {
            $problems.Add("入れない物: $relative（Debug の道具の絵。Debug の出力にだけ写す。FW12-AST-002）")
        } elseif ($relative -like 'Screenshots' -or $relative -like 'Screenshots/*' -or $relative -like 'UserData' -or $relative -like 'UserData/*') {
            $problems.Add("入れない物: $relative（手元で撮った絵か、手元の設定とセーブ）")
        } elseif (-not $item.PSIsContainer) {
            if ($forbiddenExtensions -contains $item.Extension.ToLowerInvariant()) {
                $problems.Add("入れない物: $relative（デバッグ情報、ビルドの途中の物、シェーダーの元、説明の文書）")
            } elseif ($forbiddenNames -contains $item.Name.ToLowerInvariant()) {
                $problems.Add("入れない物: $relative（Debug の道具の物か、手元の設定）")
            }
        }
    }
    $exes = @(Get-ChildItem -LiteralPath $Folder -Filter '*.exe' -File)
    if ($exes.Count -ne 1) {
        $problems.Add("exe が 1 つでない（$($exes.Count) 個）")
    }
    foreach ($required in @('NOTICES.txt', 'README.txt')) {
        if (-not (Test-Path -LiteralPath (Join-Path $Folder $required) -PathType Leaf)) {
            $problems.Add("要る物が無い: $required")
        }
    }
    $engineShaders = @(Get-ChildItem -LiteralPath (Join-Path $Folder 'EngineAssets\Shaders') -Filter '*.cso' -File -ErrorAction SilentlyContinue)
    if ($engineShaders.Count -eq 0) {
        $problems.Add('要る物が無い: EngineAssets/Shaders/*.cso')
    }
    # exe と、配る物の頭に置いた DLL（ゲームが足したライブラリ）の依存を、同じ決まりで見る（DLL が VC++ のランタイムの DLL を読むと、
    # exe を /MT にしても再頒布パッケージの無い PC で起動しない。8i のレビューで、そうだった WinPixEventRuntime.dll をやめた）
    # Media Foundation の DLL は import しない（8g。MediaFoundationDecoder が手で読む。import すると、Media Foundation の無い PC で
    # WAV しか使わないゲームの exe も起動しなくなる）
    # 名前は、mf で始まる物（MFC のランタイムの mfc<数字> と mfcm<数字> は除く。下の VC++ のランタイムの枝が見る）と、evr、wmvcore、wmasf
    # 入れない物に挙げた名前の DLL（dxil.dll など）は、上で問題にしたので依存を見ない
    $binaries = @($exes) + @(Get-ChildItem -LiteralPath $Folder -Filter '*.dll' -File | Where-Object { $forbiddenNames -notcontains $_.Name.ToLowerInvariant() })
    if ($exes.Count -eq 1) {
        $system32 = Get-System32
        foreach ($binary in $binaries) {
            $imports = Get-Imports $Dumpbin $binary.FullName -AllowFailure
            if ($null -eq $imports) {
                $problems.Add("dumpbin で読めない（壊れているか、exe や DLL でない）: $($binary.Name)")
                continue
            }
            foreach ($dll in $imports) {
                $lower = $dll.ToLowerInvariant()
                if ($lower -match '^(mf(?!cm?\d)[a-z0-9_]*|evr|wmvcore|wmasf)\.dll$') {
                    $problems.Add("$($binary.Name) が Media Foundation の DLL を import している: $dll（Media Foundation の無い PC（Windows の N エディションで Media Feature Pack を入れていない物）で起動しなくなる。exe が import しているなら、MediaFoundationDecoder の、手で読む関数の表に足す。8g）")
                } elseif ($lower -match '^(msvcp|msvcr|vcruntime|concrt|vccorlib|vcomp|ucrtbased|mfc)') {
                    $problems.Add("$($binary.Name) が VC++ のランタイムの DLL を読む: $dll（exe は C++ のランタイムを静的にリンクする（/MT。Directory.Build.props）。DLL は、VC++ のランタイムを読まない物を使う。再頒布パッケージの無い PC で起動しない）")
                } elseif (Test-Path -LiteralPath (Join-Path $Folder $dll) -PathType Leaf) {
                    continue
                } elseif ($lower -like 'api-ms-win-*' -or $lower -like 'ext-ms-*') {
                    continue
                } elseif (-not (Test-Path -LiteralPath (Join-Path $system32 $dll) -PathType Leaf)) {
                    $problems.Add("$($binary.Name) が読む DLL が、配る物にも Windows（$system32）にも無い: $dll")
                }
            }
        }
    }
    if ($problems.Count -gt 0) {
        Stop-Package (@("配る物の確かめで止まった（$($problems.Count) 件。FW12-AST-002）: $Folder") + @($problems | ForEach-Object { "  $_" }))
    }
}

function Copy-PackageFile([string]$Source, [string]$StageRoot, [string]$RelativePath) {
    $destination = Join-Path $StageRoot ($RelativePath -replace '/', '\')
    [void][System.IO.Directory]::CreateDirectory([System.IO.Path]::GetDirectoryName($destination))
    [System.IO.File]::Copy($Source, $destination, $true)
}

# 雛形の # の行を除き、{名前} を埋め、CRLF と BOM 付き UTF-8 で書く
function Write-FromTemplate([string]$TemplatePath, [string]$Destination, [hashtable]$Values) {
    if (-not (Test-Path -LiteralPath $TemplatePath -PathType Leaf)) {
        Stop-Package @("雛形が無い: $TemplatePath")
    }
    $kept = @(Read-TextLines $TemplatePath | Where-Object { -not $_.StartsWith('#') })
    $text = ($kept -join "`r`n").Trim() + "`r`n"
    foreach ($key in $Values.Keys) {
        $text = $text.Replace('{' + $key + '}', $Values[$key])
    }
    $left = [regex]::Matches($text, '\{(GameTitle|GameName|GameVersion|Commit)\}')
    if ($left.Count -gt 0) {
        Stop-Package @("雛形の埋め残し: $TemplatePath")
    }
    [System.IO.File]::WriteAllText($Destination, $text, $script:Utf8Bom)
}

function New-PackageZip([string]$StageRoot, [string]$ZipPath, [string]$TopName) {
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    if (Test-Path -LiteralPath $ZipPath) {
        [System.IO.File]::Delete($ZipPath)
    }
    $files = @(Get-ChildItem -LiteralPath $StageRoot -Recurse -File -Force | Sort-Object FullName)
    $stream = [System.IO.File]::Open($ZipPath, [System.IO.FileMode]::CreateNew)
    try {
        $archive = [System.IO.Compression.ZipArchive]::new($stream, [System.IO.Compression.ZipArchiveMode]::Create)
        try {
            foreach ($file in $files) {
                # zip の中の名前の区切りは / にする（Compress-Archive と ZipFile.CreateFromDirectory は、PowerShell 5.1 では \ にする）
                $entryName = $TopName + '/' + (Get-RelativePath $StageRoot $file.FullName)
                [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.FullName, $entryName, [System.IO.Compression.CompressionLevel]::Optimal)
            }
        } finally {
            $archive.Dispose()
        }
    } finally {
        $stream.Dispose()
    }
    return $files
}

function Invoke-Package {
    $startedAt = Get-Date
    if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
        Stop-Package @('git が無い（PATH に Git for Windows が要る）')
    }
    $game = Read-GameInfo
    $packageName = "$($game['kGameName'])_$($game['kGameVersion'])"
    $isDirty = Test-WorkTree
    $commit = ((Invoke-Git @('rev-parse', '--short', 'HEAD')).Lines)[0].Trim()
    if ($isDirty) {
        $commit += '+dirty'
    }
    Write-Step "配る物を作る: $($game['kGameTitle'])（$packageName。コミット $commit）"

    Write-Step 'NOTICES の抜けの確かめ'
    Test-Notices

    $visualStudio = Find-VisualStudio
    $dumpbin = Find-Dumpbin $visualStudio
    $buildDirectory = Join-Path $script:RepoRoot 'Build\x64\Release'
    if ($SkipBuild) {
        Write-Step 'ビルドしない（-SkipBuild。今の Build/x64/Release を使う）'
        Write-Host '注意: 出力が今のコミットのビルドかは確かめない（README.txt の版の印は HEAD のまま。ソースを直した後は -SkipBuild を付けない）'
    } else {
        Write-Step 'Release のビルド（/p:CI=true。警告もエラーにする）'
        $msbuild = Join-Path $visualStudio 'MSBuild\Current\Bin\MSBuild.exe'
        if (-not (Test-Path -LiteralPath $msbuild -PathType Leaf)) {
            Stop-Package @("MSBuild.exe が無い: $msbuild")
        }
        # ルートの .sln を 1 つだけ使う（FW12 は DirectX12_Framework.sln、ゲームは DirectX12_Game00.sln など。名前で決め打ちしない）
        $solutions = @(Get-ChildItem -LiteralPath $script:RepoRoot -Filter '*.sln' -File | Where-Object { $_.Extension -ieq '.sln' })
        if ($solutions.Count -ne 1) {
            $names = if ($solutions.Count -gt 0) { ($solutions | ForEach-Object { $_.Name }) -join '、' } else { '無し' }
            Stop-Package @("リポジトリのルートの .sln が 1 つでない（$($solutions.Count) 個: $names）。ビルドする .sln を 1 つだけ置く（-SkipBuild なら、ビルドせずに今の出力を使う）")
        }
        Write-Host "ビルドする .sln: $($solutions[0].Name)"
        & $msbuild $solutions[0].FullName /m /nologo /v:minimal /p:Configuration=Release /p:Platform=x64 /p:CI=true | Out-Host
        if ($LASTEXITCODE -ne 0) {
            Stop-Package @("ビルドが失敗した（終わりのコード $LASTEXITCODE）。上の誤りと警告を直す")
        }
    }
    $builtExes = @(Get-ChildItem -LiteralPath $buildDirectory -Filter '*.exe' -File -ErrorAction SilentlyContinue)
    if ($builtExes.Count -ne 1) {
        Stop-Package @("Release の出力に exe が 1 つでない（$($builtExes.Count) 個）: $buildDirectory")
    }

    $outputDirectory = if ($OutputRoot) { Resolve-UserPath $OutputRoot } else { Join-Path $script:RepoRoot 'Build\Package' }
    if ($script:RepoRoot.StartsWith($outputDirectory + '\', [System.StringComparison]::OrdinalIgnoreCase) -or $outputDirectory -ieq $script:RepoRoot -or $outputDirectory.Length -le 3) {
        Stop-Package @("集める先にできないフォルダ（リポジトリそのものか、その上か、ドライブの頭）: $outputDirectory")
    }
    $stage = Join-Path $outputDirectory $packageName
    Write-Step "集める: $stage"
    if (Test-Path -LiteralPath $stage) {
        [System.IO.Directory]::Delete($stage, $true)
    }
    [void][System.IO.Directory]::CreateDirectory($stage)
    $missing = New-Object 'System.Collections.Generic.List[string]'

    # exe（名前は kGameName）と、exe が読む DLL のうち出力の隣にある物（8i の後の FW12 には無い。ゲームが DLL のライブラリを足したとき用。
    # 出力に残った古い DLL（8i の前の WinPixEventRuntime.dll など）は、exe が読まないので写さない）
    Copy-PackageFile $builtExes[0].FullName $stage "$($game['kGameName']).exe"
    foreach ($dll in (Get-Imports $dumpbin $builtExes[0].FullName)) {
        $local = Join-Path $buildDirectory $dll
        if (Test-Path -LiteralPath $local -PathType Leaf) {
            Copy-PackageFile $local $stage $dll
        }
    }

    # Engine のシェーダー: EngineAssets/Shaders/*{VS,PS,CS,MS,Lib}.hlsl（まだ git add していない物も。無視される物を除く）ごとに、出力の .cso
    # （PathTrace*.hlsl は Debug の「表示」の描き方だけが使い、Release ではビルドから外す（Directory.Build.targets）。配る物に入れない）
    foreach ($source in @((Invoke-Git @('ls-files', '--cached', '--others', '--exclude-standard', '--', 'EngineAssets/Shaders')).Lines | Sort-Object -Unique | Where-Object { $_ -match '^EngineAssets/Shaders/[^/]+(VS|PS|CS|MS|Lib)\.hlsl$' -and $_ -notmatch '^EngineAssets/Shaders/PathTrace' })) {
        $name = [System.IO.Path]::GetFileNameWithoutExtension($source)
        $cso = Join-Path $buildDirectory "EngineAssets\Shaders\$name.cso"
        if (Test-Path -LiteralPath $cso -PathType Leaf) {
            Copy-PackageFile $cso $stage "EngineAssets/Shaders/$name.cso"
        } else {
            $missing.Add("ビルドの出力に無い: EngineAssets/Shaders/$name.cso（$source の .cso）")
        }
    }

    # Game の資産: 追跡している Assets のファイルを作業ツリーから写す（Assets/Private、説明の *.md、Game のシェーダーの元は写さない）。
    # Game のシェーダーは、.hlsl ごとに出力の .cso を写す
    $skippedMarkdown = 0
    $skippedShaderSources = 0
    foreach ($path in @((Invoke-Git @('ls-files', '--', 'Assets')).Lines)) {
        if ($path -like 'Assets/Private/*') {
            continue
        }
        if ($path -like '*.md') {
            $skippedMarkdown++
            continue
        }
        if ($path -match '^Assets/Shaders/.+\.hlsli?$') {
            $skippedShaderSources++
            if ($path -match '^(Assets/Shaders/(?:.+/)?)([^/]+(?:VS|PS|CS|MS|Lib))\.hlsl$') {
                $relativeCso = $Matches[1] + $Matches[2] + '.cso'
                $cso = Join-Path $buildDirectory ($relativeCso -replace '/', '\')
                if (Test-Path -LiteralPath $cso -PathType Leaf) {
                    Copy-PackageFile $cso $stage $relativeCso
                } else {
                    $missing.Add("ビルドの出力に無い: $relativeCso（$path の .cso。.vcxproj に CustomBuild の項目があるか）")
                }
            }
            continue
        }
        $source = Join-Path $script:RepoRoot ($path -replace '/', '\')
        if (Test-Path -LiteralPath $source -PathType Leaf) {
            Copy-PackageFile $source $stage $path
        } else {
            $missing.Add("追跡しているのに作業ツリーに無い: $path")
        }
    }
    if ($missing.Count -gt 0) {
        Stop-Package (@('集める物が足りない:') + @($missing | ForEach-Object { "  $_" }))
    }

    $values = @{
        GameTitle   = $game['kGameTitle']
        GameName    = $game['kGameName']
        GameVersion = $game['kGameVersion']
        Commit      = $commit
    }
    $noticesTemplate = Get-PackageTemplate 'Notices.txt'
    $readMeTemplate = Get-PackageTemplate 'ReadMe.txt'
    Write-Host "雛形: NOTICES.txt ← $($noticesTemplate.Shown)、README.txt ← $($readMeTemplate.Shown)"
    Write-FromTemplate $noticesTemplate.Path (Join-Path $stage 'NOTICES.txt') $values
    Write-FromTemplate $readMeTemplate.Path (Join-Path $stage 'README.txt') $values

    Write-Step '確かめ（入れない物、要る物、exe と隣の DLL が読む DLL）'
    Test-PackageFolder $stage $dumpbin
    Write-Host '入れない物は無く、要る物はそろい、exe が読む DLL は配る物か Windows にある'

    $zipPath = Join-Path $outputDirectory "$packageName.zip"
    Write-Step "zip: $zipPath"
    $files = @(New-PackageZip $stage $zipPath $packageName)

    Write-Step "中身（$($files.Count) ファイル）"
    $total = 0
    foreach ($file in $files) {
        $total += $file.Length
        Write-Host ('  {0,12:N0}  {1}' -f $file.Length, (Get-RelativePath $stage $file.FullName))
    }
    $privateFiles = @((Invoke-Git @('ls-files', '--others', '--ignored', '--exclude-standard', '--', 'Assets/Private')).Lines).Count
    Write-Host ('  合わせて {0:N0} バイト。zip は {1:N0} バイト' -f $total, (Get-Item -LiteralPath $zipPath).Length)
    Write-Host "入れなかった物: Assets/Private の下の素材 $privateFiles 個（git が無視している物）、説明の *.md $skippedMarkdown 個、Game のシェーダーの元（.hlsl と .hlsli）$skippedShaderSources 個、Debug の物（pdb、DXC の DLL、imgui.ini、EngineAssets/Editor の道具の絵）"
    Write-Host ('終わり（{0:N0} 秒）: {1}' -f ((Get-Date) - $startedAt).TotalSeconds, $zipPath)
}

$exitCode = 0
$previousOutputEncoding = $null
try {
    try {
        $previousOutputEncoding = [Console]::OutputEncoding
        [Console]::OutputEncoding = $script:Utf8
    } catch {
        $previousOutputEncoding = $null
    }
    if ($CheckFolder) {
        $folder = Resolve-UserPath $CheckFolder
        Write-Step "確かめだけ: $folder"
        Test-PackageFolder $folder (Find-Dumpbin (Find-VisualStudio))
        Write-Host '入れない物は無く、要る物はそろい、exe が読む DLL は配る物か Windows にある'
    } else {
        Invoke-Package
    }
} catch [System.OperationCanceledException] {
    $exitCode = 1
} catch {
    Write-Host "!! 思わぬ誤りで止まった: $($_.Exception.Message)"
    Write-Host "   $($_.InvocationInfo.PositionMessage)"
    $exitCode = 1
} finally {
    if ($null -ne $previousOutputEncoding) {
        try {
            [Console]::OutputEncoding = $previousOutputEncoding
        } catch {
        }
    }
}
exit $exitCode
