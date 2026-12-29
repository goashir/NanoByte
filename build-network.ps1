# Pinned, static HTTP dependencies. Keep generated files out of the source tree.
$ErrorActionPreference = 'Stop'
$root = "$PSScriptRoot/build/deps"
$prefix = "$root/install"
$ssl = "$root/openssl-3.5.10"
$sslFlags = 'mingw64 no-shared no-tests no-apps no-docs no-legacy no-engine no-dso no-module no-autoload-config no-makedepend -Os'
$stamp = "$prefix/network.sha256"
$lexborPatch = "$PSScriptRoot/patches/lexbor-css-recovery.patch"
$key = (Get-FileHash -LiteralPath $PSCommandPath -Algorithm SHA256).Hash +
       (Get-FileHash -LiteralPath $lexborPatch -Algorithm SHA256).Hash
if ((Test-Path $stamp) -and (Get-Content $stamp) -eq $key -and
    (Test-Path "$prefix/lib/libcurl.a") -and (Test-Path "$prefix/lib/libzs.a") -and
    (Test-Path "$ssl/libssl.a") -and (Test-Path "$ssl/libcrypto.a") -and
    (Test-Path "$prefix/lib/libnghttp3.a") -and (Test-Path "$prefix/lib/libngtcp2.a") -and
    (Test-Path "$prefix/lib/libngtcp2_crypto_ossl.a") -and (Test-Path "$prefix/include/curl/curl.h") -and
    (Test-Path "$prefix/lib/liblexbor_static.a") -and (Test-Path "$prefix/include/lexbor/html/html.h")) { return }

function Get-NetworkSource($name, $url, $hash, $timeout=180) {
    $file = "$root/$name.tar.gz"
    if ($url.EndsWith('.xz')) { $file = "$root/$name.tar.xz" }
    if (!(Test-Path $file) -or (Get-FileHash $file -Algorithm SHA256).Hash -ne $hash) {
        & curl.exe -fsSL --proto '=https' --retry 3 --max-time $timeout -o $file $url
        if ($LASTEXITCODE -or (Get-FileHash $file -Algorithm SHA256).Hash -ne $hash) {
            throw "Could not verify $name"
        }
    }
    & tar.exe --exclude "*/tests/cli-tests/bin/*" -xf $file -C $root
    if ($LASTEXITCODE) { throw "Cannot unpack $name" }
}
function Build-NetworkLibrary($name, $flags, $subdir='') {
    $output = "$root/$name-build"
    if ($name -like 'curl-*') { $output += '-h3' }
    $base = @('-G','Ninja','-DCMAKE_C_COMPILER=gcc.exe',"-DCMAKE_INSTALL_PREFIX=$prefix",'-DCMAKE_INSTALL_LIBDIR=lib','-DCMAKE_BUILD_TYPE=MinSizeRel')
    & cmake.exe -S "$root/$name$subdir" -B $output @base @flags
    if ($LASTEXITCODE) { throw "Cannot configure $name" }
    & cmake.exe --build $output --parallel 4 --target install
    if ($LASTEXITCODE) { throw "Cannot build $name" }
}

function Build-OpenSSL {
    if ((Test-Path "$ssl/libssl.a") -and (Test-Path "$ssl/libcrypto.a") -and
        (Test-Path "$ssl/built.txt") -and (Get-Content "$ssl/built.txt") -eq $sslFlags) { return }
    Get-NetworkSource 'openssl-3.5.10' 'https://github.com/openssl/openssl/releases/download/openssl-3.5.10/openssl-3.5.10.tar.gz' '809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03'
    $git = (Get-Command git.exe -ErrorAction Stop).Source
    $usr = Join-Path (Split-Path (Split-Path $git)) 'usr/bin'
    if (!(Test-Path "$usr/perl.exe")) { throw 'Install Git for Windows with its bundled Perl and sh' }
    $savedPath = $env:PATH
    $savedPerl = $env:PERL5LIB
    Push-Location $ssl
    try {
        # Git for Windows ships a minimal Perl. Configure uses just can_run
        # and the help/error path of Pod::Usage. Keep these local to this build.
        New-Item -ItemType Directory -Force util/perl/IPC,util/perl/Pod | Out-Null
        @'
package IPC::Cmd;
use File::Spec;
sub can_run {
    my ($exe) = @_;
    for my $dir (File::Spec->path) {
        my $file = File::Spec->catfile($dir, $exe);
        return $file if -f $file && -x $file;
    }
    return undef;
}
1;
'@ | Set-Content util/perl/IPC/Cmd.pm -Encoding ascii
        @'
package Pod::Usage;
use Exporter qw(import);
our @EXPORT = qw(pod2usage);
sub pod2usage { die "Invalid OpenSSL configuration arguments" }
1;
'@ | Set-Content util/perl/Pod/Usage.pm -Encoding ascii
        $env:PATH = "$usr;$savedPath"
        $env:PERL5LIB = './util/perl'
        $options = $sslFlags.Split(' ')
        & perl.exe Configure @options
        if ($LASTEXITCODE) { throw 'Cannot configure OpenSSL' }
        & mingw32-make.exe -s -j6 PERL=perl.exe SHELL=sh.exe build_libs
        if ($LASTEXITCODE) { throw 'Cannot build OpenSSL' }
        $sslFlags | Set-Content built.txt -Encoding ascii
    } finally {
        $env:PATH = $savedPath
        $env:PERL5LIB = $savedPerl
        Pop-Location
    }
}

if (Test-Path "$PSScriptRoot/build/tools/cmake/data/bin/cmake.exe") {
    $env:PATH = "$PSScriptRoot/build/tools/cmake/data/bin;$env:PATH"
}
Get-Command cmake.exe,ninja.exe,gcc.exe -ErrorAction Stop | Out-Null
New-Item -ItemType Directory -Force $root | Out-Null
# Pinned post-3.0 snapshot. Never build a moving branch or an unverified archive.
$lexbor = '3a79abc17bacc2a4cec2cfa86caae8327b9d0865'
Get-NetworkSource "lexbor-$lexbor" "https://codeload.github.com/lexbor/lexbor/tar.gz/$lexbor" '34fd9125c128a30e23ccf22488d2f4fbf4b6a9372c040a4ac09c22e2b4e0b904' 1200
& git.exe -C $PSScriptRoot apply --no-index "--directory=build/deps/lexbor-$lexbor" $lexborPatch
if ($LASTEXITCODE) { throw 'Cannot apply the Lexbor CSS recovery patch' }
Build-NetworkLibrary "lexbor-$lexbor" @('-DLEXBOR_BUILD_SHARED=OFF','-DLEXBOR_BUILD_STATIC=ON')
Get-NetworkSource 'zlib-1.4' 'https://zlib.net/zlib-1.4.tar.gz' '02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584'
Get-NetworkSource 'curl-8.24.0' 'https://curl.se/download/curl-8.24.0.tar.xz' 'fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174'
Build-NetworkLibrary 'zlib-1.4' @('-DZLIB_BUILD_TESTING=OFF','-DZLIB_BUILD_SHARED=OFF')
Get-NetworkSource 'nghttp2-1.68.0' 'https://codeload.github.com/nghttp2/nghttp2/tar.gz/refs/tags/v1.68.0' '07dfdadf670193baa7d6c23a007afa6ff2d3e4301b2a701c41dfd053e3468f09'
Get-NetworkSource 'brotli-1.2.0' 'https://codeload.github.com/google/brotli/tar.gz/refs/tags/v1.2.0' '816c96e8e8f193b40151dad7e8ff37b1221d019dbcb9c35cd3fadbfe6477dfec'
Get-NetworkSource 'zstd-1.5.7' 'https://codeload.github.com/facebook/zstd/tar.gz/refs/tags/v1.5.7' '37d7284556b20954e56e1ca85b80226768902e2edabd3b649e9e72c0c9012ee3'
Build-NetworkLibrary 'nghttp2-1.68.0' @('-DENABLE_LIB_ONLY=ON','-DBUILD_SHARED_LIBS=OFF','-DBUILD_STATIC_LIBS=ON','-DBUILD_TESTING=OFF')
Build-NetworkLibrary 'brotli-1.2.0' @('-DBUILD_SHARED_LIBS=OFF','-DBROTLI_BUILD_TOOLS=OFF','-DBROTLI_DISABLE_TESTS=ON')
Build-NetworkLibrary 'zstd-1.5.7' @('-DZSTD_BUILD_SHARED=OFF','-DZSTD_BUILD_PROGRAMS=OFF','-DZSTD_BUILD_TESTS=OFF','-DZSTD_MULTITHREAD_SUPPORT=OFF') '/build/cmake'
Build-OpenSSL
$tls = @('-DOPENSSL_USE_STATIC_LIBS=ON',"-DOPENSSL_INCLUDE_DIR=$ssl/include",
    "-DSSL_EAY:FILEPATH=$ssl/libssl.a","-DLIB_EAY:FILEPATH=$ssl/libcrypto.a")
$quic = @('-DENABLE_LIB_ONLY=ON','-DENABLE_SHARED_LIB=OFF','-DENABLE_STATIC_LIB=ON','-DBUILD_TESTING=OFF')
Get-NetworkSource 'nghttp3-1.20.0' 'https://github.com/ngtcp2/nghttp3/releases/download/v1.20.0/nghttp3-1.20.0.tar.xz' 'f1a1e398cf4351e9f9949165cb8e5051888762e1c69dc0b0d47deb348d1d7864'
Get-NetworkSource 'ngtcp2-1.27.1' 'https://codeload.github.com/ngtcp2/ngtcp2/tar.gz/refs/tags/v1.27.1' '01a8357d3a99f3acff9ab030964ce956c323e339a91fbacb159e6b0e1e7956ed'
Build-NetworkLibrary 'nghttp3-1.20.0' $quic
Build-NetworkLibrary 'ngtcp2-1.27.1' ($quic + $tls + '-DENABLE_OPENSSL=ON')
$disabled = 'DICT','FTP','FILE','GOPHER','IMAP','LDAP','LDAPS','MQTT','POP3','RTSP','SMTP','TELNET','TFTP','WEBSOCKETS','DOH','IPFS','NETRC','AWS'
$flags = @(
    '-DBUILD_CURL_EXE=OFF','-DBUILD_SHARED_LIBS=OFF','-DBUILD_STATIC_LIBS=ON','-DBUILD_TESTING=OFF',
    '-DBUILD_LIBCURL_DOCS=OFF','-DBUILD_MISC_DOCS=OFF','-DENABLE_CURL_MANUAL=OFF','-DCURL_USE_PKGCONFIG=OFF',
    '-DCURL_USE_SCHANNEL=OFF','-DCURL_USE_OPENSSL=ON','-DUSE_NGTCP2=ON',
    '-DCURL_DISABLE_OPENSSL_AUTO_LOAD_CONFIG=ON','-DCURL_CA_BUNDLE=none','-DCURL_CA_PATH=none',
    '-DUSE_WIN32_IDN=ON','-DCURL_USE_LIBSSH2=OFF',
    '-DCURL_USE_LIBPSL=OFF','-DUSE_NGHTTP2=ON','-DCURL_ZSTD=ON','-DCURL_BROTLI=ON',
    "-DCMAKE_PREFIX_PATH=$prefix",'-DCURL_USE_STATIC_LIBS=ON','-DCMAKE_C_FLAGS=-DNGHTTP2_STATICLIB -DNGHTTP3_STATICLIB -DNGTCP2_STATICLIB',
    '-DCURL_ZLIB=ON',"-DZLIB_LIBRARY=$prefix/lib/libzs.a","-DZLIB_INCLUDE_DIR=$prefix/include"
)
$flags += $disabled | ForEach-Object { "-DCURL_DISABLE_$_=ON" }
Build-NetworkLibrary 'curl-8.24.0' ($flags + $tls)
if (!(Select-String -Quiet -Path "$prefix/lib/pkgconfig/libcurl.pc" -Pattern '^supported_features=.*HTTP2 .*HTTP3 ')) {
    throw 'The static libcurl build requires HTTP/2 and HTTP/3'
}
$key | Set-Content $stamp -Encoding ascii
