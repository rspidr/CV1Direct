$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot)
$manifest = Join-Path $PSScriptRoot 'rust/Cargo.toml'
$cargo = (Get-Command cargo -ErrorAction SilentlyContinue).Source
if (!$cargo) { $cargo = Join-Path $env:USERPROFILE '.cargo/bin/cargo.exe' }
$target = Join-Path $PSScriptRoot 'rust/target'
& $cargo build --manifest-path $manifest --target-dir $target --release --locked
if ($LASTEXITCODE) { throw 'Rust menu build failed.' }
Copy-Item -LiteralPath (Join-Path $target 'release/cv1direct-menu.exe') -Destination (Join-Path $root 'CV1Direct.exe') -Force

# CV1 Display remains the standalone Windows Forms edition.
$csc = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
& $csc /nologo /optimize+ /target:winexe /define:DISPLAY "/win32icon:$PSScriptRoot\logo.ico" "/out:$root\CV1Display.exe" /r:System.Web.Extensions.dll /r:System.Windows.Forms.dll /r:System.Drawing.dll "/resource:$PSScriptRoot\logo_neon.png,CV1Logo.png" "$PSScriptRoot\Menu.cs"
if ($LASTEXITCODE) { throw 'Display menu build failed.' }
