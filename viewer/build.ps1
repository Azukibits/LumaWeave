$ErrorActionPreference="Stop"
$dest="build\LumaWeave"
New-Item -Type Directory -Force $dest | Out-Null
Copy-Item build/lw_gpu.dll,build/color0.dxil,build/color1.dxil $dest
& "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /target:winexe /platform:x64 /optimize+ "/out:$dest\LumaWeave.exe" viewer\Viewer.cs
if ($LASTEXITCODE) { throw "Viewer compilation failed" }
$p=Start-Process "$dest\LumaWeave.exe" -ArgumentList "--test" -PassThru -Wait -WindowStyle Hidden
if ($p.ExitCode) { throw "GPU test failed: $($p.ExitCode)" }
Write-Output "Viewer self-test passed"
Copy-Item viewer/*.txt $dest
