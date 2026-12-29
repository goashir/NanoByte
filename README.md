# NanoByte 0.01

**Every byte matters.**

NanoByte is a lightweight native Windows browser prototype written in C++20.
This offline preview lets you try tabs, bookmarks, session restore, address suggestions and permission prompts. It does not load websites or grant device access.

## See NanoByte in action

<p align="center">
  <a href="https://raw.githubusercontent.com/goashir/NanoByte/master/intro.mp4"><img src="Graphic/intro.png" width="480" alt="NanoByte Browser in Windows Task Manager"></a><br>
  <a href="https://raw.githubusercontent.com/goashir/NanoByte/master/intro.mp4">برای مشاهده ویدئو کلیک کنید</a>
</p>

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
