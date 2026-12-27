# Install a pinned, self-contained LLVM/MinGW toolchain on the hosted runner.
$ErrorActionPreference = 'Stop'
$version = '20261215'
$name = "llvm-mingw-$version-ucrt-x86_64"
$digest = '3a8a99a53ba23f48e8f9c41214e3170a97aeb1b0b7d9dd2eb4e2c514669a2797'
$url = "https://github.com/mstorsjo/llvm-mingw/releases/download/$version/$name.zip"
$zip = Join-Path $env:RUNNER_TEMP "$name.zip"
curl.exe --fail --location --retry 3 --silent --show-error $url -o $zip
if ($LASTEXITCODE -ne 0 -or (Get-FileHash $zip -Algorithm SHA256).Hash -ne $digest) {
    throw 'LLVM-MinGW download or SHA-256 verification failed'
}
tar.exe -xf $zip -C $env:RUNNER_TEMP
if ($LASTEXITCODE -ne 0) { throw 'LLVM-MinGW extraction failed' }
$root = Join-Path $env:RUNNER_TEMP $name
$bin = Join-Path $root 'bin'
$bin | Out-File -Append -Encoding utf8 $env:GITHUB_PATH
"LLVM_MINGW_ROOT=$root" | Out-File -Append -Encoding utf8 $env:GITHUB_ENV
$env:PATH = "$bin;$env:PATH"
$prefix = "$bin/x86_64-w64-mingw32".Replace('\','/')
& "$prefix-clang++.exe" --version
cmake -G Ninja -S . -B build "-DCMAKE_C_COMPILER=$prefix-clang.exe" "-DCMAKE_CXX_COMPILER=$prefix-clang++.exe" "-DCMAKE_RC_COMPILER=$prefix-windres.exe" -DCMAKE_BUILD_TYPE=MinSizeRel -DMYGROK_LLVM_MINGW=ON
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed' }
