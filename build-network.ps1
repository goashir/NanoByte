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
    $file = "$root/$name.tar.gz"
    if ($url.EndsWith('.xz')) { $file = "$root/$name.tar.xz" }
    if (!(Test-Path $file) -or (Get-FileHash $file -Algorithm SHA256).Hash -ne $hash) {
        & curl.exe -fsSL --proto '=https' --retry 3 --max-time 180 -o $file $url
        if ($LASTEXITCODE -or (Get-FileHash $file -Algorithm SHA256).Hash -ne $hash) {
            throw "Could not verify $name"
        }
    }
    & tar.exe --exclude "*/tests/cli-tests/bin/*" -xf $file -C $root
    if ($LASTEXITCODE) { throw "Cannot unpack $name" }
}
function Build-NetworkLibrary($name, $flags, $subdir='') {
    $output = "$root/$name-build"
    $base = @('-G','Ninja','-DCMAKE_C_COMPILER=gcc.exe',"-DCMAKE_INSTALL_PREFIX=$prefix",'-DCMAKE_INSTALL_LIBDIR=lib','-DCMAKE_BUILD_TYPE=MinSizeRel')
    & cmake.exe -S "$root/$name$subdir" -B $output @base @flags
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
Get-NetworkSource 'nghttp2-1.68.0' 'https://codeload.github.com/nghttp2/nghttp2/tar.gz/refs/tags/v1.68.0' '07dfdadf670193baa7d6c23a007afa6ff2d3e4301b2a701c41dfd053e3468f09'
Get-NetworkSource 'brotli-1.2.0' 'https://codeload.github.com/google/brotli/tar.gz/refs/tags/v1.2.0' '816c96e8e8f193b40151dad7e8ff37b1221d019dbcb9c35cd3fadbfe6477dfec'
Get-NetworkSource 'zstd-1.5.7' 'https://codeload.github.com/facebook/zstd/tar.gz/refs/tags/v1.5.7' '37d7284556b20954e56e1ca85b80226768902e2edabd3b649e9e72c0c9012ee3'
Build-NetworkLibrary 'nghttp2-1.68.0' @('-DENABLE_LIB_ONLY=ON','-DBUILD_SHARED_LIBS=OFF','-DBUILD_STATIC_LIBS=ON','-DBUILD_TESTING=OFF')
Build-NetworkLibrary 'brotli-1.2.0' @('-DBUILD_SHARED_LIBS=OFF','-DBROTLI_BUILD_TOOLS=OFF','-DBROTLI_DISABLE_TESTS=ON')
Build-NetworkLibrary 'zstd-1.5.7' @('-DZSTD_BUILD_SHARED=OFF','-DZSTD_BUILD_PROGRAMS=OFF','-DZSTD_BUILD_TESTS=OFF','-DZSTD_MULTITHREAD_SUPPORT=OFF') '/build/cmake'
$disabled = 'DICT','FTP','FILE','GOPHER','IMAP','LDAP','LDAPS','MQTT','POP3','RTSP','SMTP','TELNET','TFTP','WEBSOCKETS','DOH','IPFS','NETRC','AWS'
$flags = @(
    '-DBUILD_CURL_EXE=OFF','-DBUILD_SHARED_LIBS=OFF','-DBUILD_STATIC_LIBS=ON','-DBUILD_TESTING=OFF',
    '-DBUILD_LIBCURL_DOCS=OFF','-DBUILD_MISC_DOCS=OFF','-DENABLE_CURL_MANUAL=OFF','-DCURL_USE_PKGCONFIG=OFF',
    '-DCURL_USE_SCHANNEL=ON','-DCURL_USE_OPENSSL=OFF','-DUSE_WIN32_IDN=ON','-DCURL_USE_LIBSSH2=OFF',
    '-DCURL_USE_LIBPSL=OFF','-DUSE_NGHTTP2=ON','-DCURL_ZSTD=ON','-DCURL_BROTLI=ON',
    "-DCMAKE_PREFIX_PATH=$prefix",'-DCURL_USE_STATIC_LIBS=ON','-DCMAKE_C_FLAGS=-DNGHTTP2_STATICLIB',
    '-DCURL_ZLIB=ON',"-DZLIB_LIBRARY=$prefix/lib/libzs.a","-DZLIB_INCLUDE_DIR=$prefix/include"
)
$flags += $disabled | ForEach-Object { "-DCURL_DISABLE_$_=ON" }
Build-NetworkLibrary 'curl-8.24.0' $flags
$key | Set-Content $stamp -Encoding ascii
