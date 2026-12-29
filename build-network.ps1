# Pinned, static HTTP dependencies. Keep generated files out of the source tree.
$ErrorActionPreference = 'Stop'
$root = "$PSScriptRoot/build/deps"
$prefix = "$root/install"
$stamp = "$prefix/network.sha256"
$key = (Get-FileHash -LiteralPath $PSCommandPath -Algorithm SHA256).Hash
if ((Test-Path $stamp) -and (Get-Content $stamp) -eq $key -and
    (Test-Path "$prefix/lib/libcurl.a") -and (Test-Path "$prefix/lib/libzs.a") -and
    (Test-Path "$prefix/include/curl/curl.h")) { return }

function Get-NetworkSource($name, $url, $hash) {
    $file = "$root/$(Split-Path $url -Leaf)"
    if (!(Test-Path $file) -or (Get-FileHash $file -Algorithm SHA256).Hash -ne $hash) {
        & curl.exe -fsSL --proto '=https' --retry 3 --max-time 180 -o $file $url
        if ($LASTEXITCODE -or (Get-FileHash $file -Algorithm SHA256).Hash -ne $hash) {
            throw "Could not verify $name"
        }
    }
    & tar.exe -xf $file -C $root
    if ($LASTEXITCODE) { throw "Cannot unpack $name" }
}
function Build-NetworkLibrary($name, $flags) {
    $output = "$root/$name-build"
    $base = @('-G','Ninja','-DCMAKE_C_COMPILER=gcc.exe',"-DCMAKE_INSTALL_PREFIX=$prefix",'-DCMAKE_INSTALL_LIBDIR=lib','-DCMAKE_BUILD_TYPE=MinSizeRel')
    & cmake.exe -S "$root/$name" -B $output @base @flags
    if ($LASTEXITCODE) { throw "Cannot configure $name" }
    & cmake.exe --build $output --parallel 4 --target install
    if ($LASTEXITCODE) { throw "Cannot build $name" }
}

if (Test-Path "$PSScriptRoot/build/tools/cmake/data/bin/cmake.exe") {
    $env:PATH = "$PSScriptRoot/build/tools/cmake/data/bin;$env:PATH"
}
Get-Command cmake.exe,ninja.exe,gcc.exe -ErrorAction Stop | Out-Null
New-Item -ItemType Directory -Force $root | Out-Null
Get-NetworkSource 'zlib-1.4' 'https://zlib.net/zlib-1.4.tar.gz' '02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584'
Get-NetworkSource 'curl-8.24.0' 'https://curl.se/download/curl-8.24.0.tar.xz' 'fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174'
Build-NetworkLibrary 'zlib-1.4' @('-DZLIB_BUILD_TESTING=OFF','-DZLIB_BUILD_SHARED=OFF')
$disabled = 'DICT','FTP','FILE','GOPHER','IMAP','LDAP','LDAPS','MQTT','POP3','RTSP','SMTP','TELNET','TFTP','WEBSOCKETS','DOH','IPFS','NETRC','AWS'
$flags = @(
    '-DBUILD_CURL_EXE=OFF','-DBUILD_SHARED_LIBS=OFF','-DBUILD_STATIC_LIBS=ON','-DBUILD_TESTING=OFF',
    '-DBUILD_LIBCURL_DOCS=OFF','-DBUILD_MISC_DOCS=OFF','-DENABLE_CURL_MANUAL=OFF','-DCURL_USE_PKGCONFIG=OFF',
    '-DCURL_USE_SCHANNEL=ON','-DCURL_USE_OPENSSL=OFF','-DUSE_WIN32_IDN=ON','-DCURL_USE_LIBSSH2=OFF',
    '-DCURL_USE_LIBPSL=OFF','-DUSE_NGHTTP2=OFF','-DCURL_ZSTD=OFF','-DCURL_BROTLI=OFF',
    '-DCURL_ZLIB=ON',"-DZLIB_LIBRARY=$prefix/lib/libzs.a","-DZLIB_INCLUDE_DIR=$prefix/include"
)
$flags += $disabled | ForEach-Object { "-DCURL_DISABLE_$_=ON" }
Build-NetworkLibrary 'curl-8.24.0' $flags
$key | Set-Content $stamp -Encoding ascii
