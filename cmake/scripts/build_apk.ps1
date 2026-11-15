# Assembles a NativeActivity APK from the SDK's own tools, without Gradle (Milestone 8, D5):
#   aapt2 link     the manifest against the platform's android.jar
#   jar -0         the assets (packs and materials, stored so they are read in place) and the library
#   lib/<abi>/     the game's library, stripped and added uncompressed (the manifest says extractNativeLibs="false")
#   zipalign       4-byte alignment, and 16 KB pages for the library (-P 16), as Android 15 and later want
#   apksigner      signed with a debug key, made once in the build folder with keytool from the JDK
param(
	[Parameter(Mandatory = $true)][string]$Sdk,
	[Parameter(Mandatory = $true)][string]$Platform,
	[Parameter(Mandatory = $true)][string]$Manifest,
	[Parameter(Mandatory = $true)][string]$Assets,
	[Parameter(Mandatory = $true)][string]$Library,
	[Parameter(Mandatory = $true)][string]$Abi,
	[Parameter(Mandatory = $true)][string]$Keystore,
	[Parameter(Mandatory = $true)][string]$Out
)
$ErrorActionPreference = "Stop"

function Invoke-Tool([string]$exe, [string[]]$arguments) {
	& $exe @arguments
	if ($LASTEXITCODE -ne 0) { throw "$([IO.Path]::GetFileName($exe)) failed with exit code $LASTEXITCODE" }
}

$buildTools = Get-ChildItem (Join-Path $Sdk "build-tools") -Directory |
	Sort-Object { [version]($_.Name -replace '[^0-9.].*$', '') } -Descending | Select-Object -First 1
if (-not $buildTools) { throw "No build-tools in $Sdk" }
$aapt2 = Join-Path $buildTools.FullName "aapt2.exe"
$zipalign = Join-Path $buildTools.FullName "zipalign.exe"
$apksigner = Join-Path $buildTools.FullName "apksigner.bat"
$androidJar = Join-Path $Sdk "platforms\$Platform\android.jar"
if (-not (Test-Path $androidJar)) { throw "No $androidJar" }
# A JDK for keytool and apksigner: JAVA_HOME when it names one, else the one Android Studio carries.
$javaHome = @($env:JAVA_HOME, "$env:ProgramFiles\Android\Android Studio\jbr") |
	Where-Object { $_ -and (Test-Path (Join-Path $_ "bin\keytool.exe")) } | Select-Object -First 1
if (-not $javaHome) { throw "No JDK: set JAVA_HOME to one (keytool and java, for apksigner), or install Android Studio" }

$work = "$Out.parts"
Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $work | Out-Null
$base = Join-Path $work "base.apk"
$minSdk = 29
$targetSdk = ($Platform -replace '^android-', '') -replace '\..*$', ''

Invoke-Tool $aapt2 @("link", "-o", $base, "-I", $androidJar, "--manifest", $Manifest, "--min-sdk-version", "$minSdk",
	"--target-sdk-version", $targetSdk, "--debug-mode")

# The library without its debug information (the build keeps the full one for debugging), stored: Android maps it
# straight from the APK.
$strip = Get-ChildItem (Join-Path $Sdk "ndk") -Directory | Sort-Object Name -Descending |
	ForEach-Object { Join-Path $_.FullName "toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-strip.exe" } |
	Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $strip) { throw "llvm-strip not found under $Sdk\ndk" }
$libName = [IO.Path]::GetFileName($Library)
$stripped = Join-Path $work ("stripped-" + $libName)
Invoke-Tool $strip @("--strip-unneeded", "-o", $stripped, $Library)
$Library = $stripped
# The assets and the library, added with the JDK's jar: its -0 stores every entry (ZIP method 0), and it names them
# with '/'. (aapt2's -A names assets with '\' on Windows, which Android's asset manager does not find, and .NET's
# NoCompression still writes deflate, which Android refuses to map: "Failed to extract native libraries".)
$stage = Join-Path $work "stage"
New-Item -ItemType Directory -Force (Join-Path $stage "lib\$Abi") | Out-Null
Copy-Item -Recurse $Assets (Join-Path $stage "assets")
Move-Item $Library (Join-Path $stage "lib\$Abi\$libName")
$env:JAVA_HOME = $javaHome
Invoke-Tool (Join-Path $javaHome "bin\jar.exe") @("uf0M", $base, "-C", $stage, "assets", "-C", $stage, "lib")
$aligned = Join-Path $work "aligned.apk"
Invoke-Tool $zipalign @("-f", "-P", "16", "4", $base, $aligned)

if (-not (Test-Path $Keystore)) {
	# The well-known debug key convention (as Android Studio's debug.keystore): password "android", alias
	# "androiddebugkey". For development installs only; a release key is the user's to make.
	Invoke-Tool (Join-Path $javaHome "bin\keytool.exe") @("-genkeypair", "-keystore", $Keystore, "-storepass", "android",
		"-keypass", "android", "-alias", "androiddebugkey", "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000",
		"-dname", "CN=Android Debug,O=Android,C=US", "-noprompt")
}
# apksigner.bat reads JAVA_HOME itself, and refuses one that names no JDK.
$env:JAVA_HOME = $javaHome
$env:PATH = (Join-Path $javaHome "bin") + ";" + $env:PATH
Invoke-Tool $apksigner @("sign", "--ks", $Keystore, "--ks-pass", "pass:android", "--key-pass", "pass:android",
	"--ks-key-alias", "androiddebugkey", "--out", $Out, $aligned)
Invoke-Tool $apksigner @("verify", $Out)
Remove-Item -Recurse -Force $work
Write-Output ("{0}: {1:N1} MB" -f $Out, ((Get-Item $Out).Length / 1MB))
