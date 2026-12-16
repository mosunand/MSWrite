# 一键生成安装包:检查源码 → 从构建/源码组装新目录 → 检查凭据 → Inno Setup 编译
# 用法: powershell -ExecutionPolicy Bypass -File scripts\make-installer.ps1
param(
    [string]$QtBin   = "D:\Users\qt\6.8.3\mingw_64\bin",
    [string]$BuildDir = "build",
    [string]$Iscc    = "D:\Applications\innosetup\Inno Setup 6\ISCC.exe"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

# 开发者凭据全文比对:本机存在真实配置时把它纳入泄露审计。
# 注意:数组 splat 的元素按"位置参数"传递,'-KnownConfigFile' 不会被
# 当成命名参数名(实测 Windows PowerShell 5.1 直接抛 positional 错误),
# 必须用 if 分支显式传参
$devConfig = Join-Path $root 'MSWriteData\ai-providers.json'
$hasDevConfig = Test-Path $devConfig

# 1) Audit source and assemble a fresh stage directly from build/source inputs.
# Never use dist/Mswrite or another installation as an installer source.
foreach ($sourceDir in @('src','resources','scripts','installer')) {
    $dir = Join-Path $root $sourceDir
    if ($hasDevConfig) {
        & (Join-Path $PSScriptRoot 'assert-release-clean.ps1') -Path $dir -KnownConfigFile $devConfig
    } else {
        & (Join-Path $PSScriptRoot 'assert-release-clean.ps1') -Path $dir
    }
}
$stage = Join-Path $root ("build\installer-stage-" + [Guid]::NewGuid().ToString('N'))
& powershell -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "package.ps1") -QtBin $QtBin -BuildDir $BuildDir -OutputDir $stage
if ($LASTEXITCODE -ne 0) { throw "package.ps1 失败" }

# 2) Refuse private runtime files and literal credentials before compression.
if ($hasDevConfig) {
    & (Join-Path $PSScriptRoot 'assert-release-clean.ps1') -Path $stage -Release -KnownConfigFile $devConfig
} else {
    & (Join-Path $PSScriptRoot 'assert-release-clean.ps1') -Path $stage -Release
}

$files = (Get-ChildItem $stage -Recurse -File | Measure-Object).Count
$size  = "{0:N1} MB" -f ((Get-ChildItem $stage -Recurse -File | Measure-Object Length -Sum).Sum / 1MB)
Write-Output "暂存目录就绪:$stage($files 个文件,$size)"

# 3) 编译安装包
# 版本号唯一来源:src/version.h(与 CMake、程序内显示完全一致,不在这里写死)
$versionHeader = Get-Content -LiteralPath (Join-Path $root 'src\version.h') -Raw
$versionParts = @{}
foreach ($part in @('MAJOR', 'MINOR', 'PATCH')) {
    if ($versionHeader -notmatch "MSWRITE_VERSION_$part\s+(\d+)") {
        throw "src/version.h 缺少 MSWRITE_VERSION_$part"
    }
    $versionParts[$part] = $Matches[1]
}
$appVersion = "$($versionParts['MAJOR']).$($versionParts['MINOR']).$($versionParts['PATCH'])"
# 预发布后缀(可空):"beta" → 安装包显示 3.5.0-beta;数字版本保持 3.5.0
$suffixMatch = [regex]::Match($versionHeader, 'MSWRITE_VERSION_SUFFIX\s+"([^"]*)"')
$appVersionSuffix = $suffixMatch.Groups[1].Value
$appVersionDisplay = if ($appVersionSuffix) { "$appVersion-$appVersionSuffix" } else { $appVersion }
Write-Output "版本号(来自 src/version.h):$appVersionDisplay"

# exe 版本校验:打包不重新编译,旧 exe 混进新元数据的发布物必须挡下
$exePath = Join-Path $root "$BuildDir\Mswrite.exe"
if (-not (Test-Path $exePath)) { throw "找不到 $exePath —— 请先 cmake --build $BuildDir" }
$exeVersion = (Get-Item $exePath).VersionInfo.ProductVersion
if ($exeVersion -ne $appVersionDisplay) {
    throw "Mswrite.exe 版本($exeVersion)与 src/version.h($appVersionDisplay)不一致 —— 请重新编译后再打包"
}
Write-Output "exe 版本校验通过:$exeVersion"

if (-not (Test-Path $Iscc)) { throw "找不到 ISCC.exe:$Iscc" }
& $Iscc /Qp "/DStageDir=$stage" "/DAppVersion=$appVersionDisplay" "/DAppVersionNumeric=$appVersion" (Join-Path $root "installer\Mswrite.iss")
if ($LASTEXITCODE -ne 0) { throw "ISCC 编译失败:$LASTEXITCODE" }

$setup = Get-Item -LiteralPath (Join-Path $root 'dist\setup.exe')
Write-Output ""
Write-Output ("安装包完成:{0}({1:N1} MB)" -f $setup.FullName, ($setup.Length / 1MB))

# 保留便携版及已有数据/备份。每次构建使用独立暂存目录,不递归删除目录。
Write-Output "验证用暂存目录已保留:$stage；已有便携版未修改"
