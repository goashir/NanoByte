# NanoByte 0.01

**Every byte matters.**

NanoByte is a lightweight native Windows browser prototype written in C++20.
This development build fetches HTTP and HTTPS documents. It shows a UTF-8 text or source preview of up to 64 KiB. HTML layout, JavaScript and device access are not implemented. Opening or restoring a web address can contact that site.

## See NanoByte in action

<p align="center">
  <a href="https://raw.githubusercontent.com/goashir/NanoByte/master/intro.mp4"><img src="intro.png" width="480" alt="NanoByte Browser in Windows Task Manager"></a><br>
  <a href="https://raw.githubusercontent.com/goashir/NanoByte/master/intro.mp4">برای مشاهده ویدئو کلیک کنید</a>
</p>

## Local development build

Each browser window owns a tab model and an event dispatcher. WinHTTP handles networking in the window process. Separate job-limited workers still provide simulated engine lifecycle and permissions. Shared memory carries load progress and mock permission decisions. Use `about:performance` to see worker PIDs and private memory. F5 restarts a failed tab. These workers have resource limits but are not a security sandbox.

Run `./tests/resources.ps1` for a one-hour resource check or pass `-Seconds 60` for a short run. The report is written to `build/resources.csv`. The test uses an isolated profile.

## Network and downloads

Open Settings → System to switch between system, direct and custom proxy modes, clear the session, or work offline. Cookies and a small in-memory HTTP cache are separate for normal and private tabs in each window. The cache accepts explicitly public, fresh, small text responses without Vary or Set-Cookie.

Press Ctrl+J and choose Download URL. Select a task to pause, resume, retry or cancel it. Right-click for queue priority, speed caps and bulk actions. Three files can transfer concurrently per window. On normal close, unfinished tasks are saved with Windows user protection and restored paused with the same window. Resume uses a strong ETag and validated HTTP ranges. A changed file or a server without range support can require restarting from zero. Completed files retain a .download suffix and an Internet zone marker.

Run `./build.ps1 -TestBuild` followed by `python tests/network.py` for the local HTTP fixture. With OpenSSL installed it also checks rejection of an untrusted TLS certificate.

## Resource usage

| NanoByte 0.01 on Windows | Measured size |
| --- | ---: |
| RAM in use by the process (working set, including shared pages) | 24.3 MiB |
| Private committed memory | 5.6 MiB |
| NanoByte.exe on disk | 1.44 MiB |

These figures come from one snapshot of the running offline preview using PowerShell Get-Process and the size of the release executable. The two memory counters overlap. Usage varies with window size, tabs and system conditions. The preview has no web rendering engine, so these numbers do not predict memory use when browsing live sites.

## Build on Windows

Install w64devkit and add its bin directory to PATH. From PowerShell in the project directory, run the following commands.

```powershell
.\build.ps1
.\build\NanoByte.exe
```

Try Ctrl+T to open a tab, Ctrl+D to bookmark it, or enter `about:permissions` to preview the permission controls.

[راهنمای فارسی](GUIDE.fa.md)
