# Rebuild the bundled dex archive with JDK 17+ and Android SDK 35.
param([string]$Sdk = $env:ANDROID_SDK_ROOT, [string]$BuildTools = '35.0.1')
$ErrorActionPreference = 'Stop'
$platform = Join-Path $Sdk 'platforms/android-35/android.jar'
$output = Join-Path $PSScriptRoot '../res/appcatalog.jar'
$folder = New-Item -ItemType Directory -Path (Join-Path $env:TEMP ("qsc-apps-" + [guid]::NewGuid()))
try {
    & "$env:JAVA_HOME/bin/javac.exe" -encoding UTF-8 -source 8 -target 8 -cp $platform -d $folder.FullName "$PSScriptRoot/AppCatalog.java"
    if ($LASTEXITCODE) { throw 'javac failed' }
    & "$Sdk/build-tools/$BuildTools/d8.bat" --min-api 21 --lib $platform --output "$folder/catalog.jar" "$folder/org/qtscrcpy/tools/AppCatalog.class"
    if ($LASTEXITCODE) { throw 'd8 failed' }
    Copy-Item -LiteralPath "$folder/catalog.jar" -Destination $output -Force
} finally {
    if ($folder.Parent.FullName -eq (Get-Item $env:TEMP).FullName -and $folder.Name -match '^qsc-apps-[a-f0-9-]{36}$') {
        Remove-Item -LiteralPath $folder.FullName -Recurse -Force
    }
}
