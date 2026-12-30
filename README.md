# NanoByte 0.01

**Every byte matters.**

NanoByte is a lightweight native Windows browser prototype written in C++20.
This development build fetches HTTP and HTTPS documents and renders a subset of HTML and CSS. Opening or restoring a web address can contact the site and request its same-origin stylesheets and favicon. JavaScript and device access remain unavailable.

## See NanoByte in action

<p align="center">
  <a href="https://raw.githubusercontent.com/goashir/NanoByte/master/intro.mp4"><img src="intro.png" width="480" alt="NanoByte Browser in Windows Task Manager"></a><br>
  <a href="https://raw.githubusercontent.com/goashir/NanoByte/master/intro.mp4">برای مشاهده ویدئو کلیک کنید</a>
</p>

## Local development build

Each window owns its event subscriptions, history index, bookmark sets, session writer and download queue. HTTP, TLS, caching, downloads and native drawing run in the broker (the window process). Each external tab gets a dedicated [Windows AppContainer](https://learn.microsoft.com/en-us/windows/win32/secauthz/implementing-an-appcontainer) with no requested capabilities. The broker verifies the sandbox SID before resuming the process and refuses to launch an unrestricted worker. The worker decodes the response, parses HTML incrementally, builds an arena-backed DOM, matches CSS selectors and decodes the favicon. The broker handles untrusted headers, compressed data, text layout and drawing. Only bounded display records and a 32 × 32 icon cross back through shared memory.

### Document rendering

[Lexbor at 3a79abc](https://github.com/lexbor/lexbor/commit/3a79abc17bacc2a4cec2cfa86caae8327b9d0865) supplies the tokenizer, tree builder, encoding, URL, CSS and selector modules. This is a pinned development snapshot after 3.0.0. The build verifies its SHA-256. NanoByte computes inherited styles and block boxes, uses DirectWrite for bidirectional text and draws with Direct2D. Scrolling reuses the layout until the document, width, scale or drawing target changes.

- HTML input is capped at 1 MiB. Plain text, JSON and XML previews use 64 KiB. Encoding detection checks BOM, HTTP charset, HTML metadata and then UTF-8.
- Each tab worker has a 64 MiB private commit limit. Document parsers have no CPU time or rate cap. The 60-second load timeout still applies. The display snapshot has room for 8,192 records and 512 Ki UTF-16 code units.
- The prototype handles style blocks, style attributes and up to eight same-origin UTF-8 stylesheets in the head, each up to 128 KiB. The bounded network pool fetches distinct stylesheet URLs concurrently and applies them in document order. Document requests precede queued stylesheets, followed by favicons. The stylesheet phase has a separate 60-second deadline after HTML arrives. The renderer can use stylesheets that finished before the deadline. The favicon can be PNG, ICO, JPEG or GIF. Subresource redirects are disabled.
- CSS support includes basic font shorthand, inheritance, whole-value custom property references with fallback, margins, padding, borders and responsive block dimensions. Horizontal writing supports logical inline/block sizing and spacing, plus text-align start and end. Ordered and unordered HTML lists support nested outside markers, list numbering attributes and common list-style-type values. Basic HTML tables use equal-width columns, row height based on the tallest cell, colspan, captions and RTL column order. HTTP(S) links with `target="_blank"` open in a new tab; middle-click also opens links in a new tab. Right-clicking a link can open it in a new tab, copy its address or add/remove it from bookmarks. Dragging across document text, including link text, selects it; Ctrl+A selects the available document text and Ctrl+C copies the selection. Ctrl+F prompts for rendered page text, highlights and scrolls to the match; F3 and Shift+F3 cycle forward and backward with wraparound. Form controls render their initial text, checkbox and radio state, textarea content, select options and button label with native-drawn boxes. Clicking the text of explicit `<label for="…">` labels or text inside an implicit `<label>` focuses or activates its associated enabled form control. Checkbox toggles and named radio groups respond to clicks and arrow keys; each named radio group occupies one Tab stop. Tab and Shift+Tab move through enabled controls, and focused controls can be activated with Space or Enter where appropriate. Single-line text and password inputs plus textareas use native edit controls and retain their values in the document. Email inputs perform basic address validation at form submission, including comma-separated values for `multiple`; URL inputs validate supported HTTP and HTTPS addresses. Single selects change with arrow keys, Home, End, Page Up and Page Down; disabled options stay visible but cannot be chosen. Select options also open in a themed popup and retain the selected option per document; the popup shows up to 24 choices. Multiple selects toggle options across popup openings and submit one name/value pair per selected option. Named controls submit using `GET` or `POST` with URL-encoded fields, including hidden values and the activated submit button. Submit buttons can override the action or method, choose a new tab with `formtarget="_blank"`, and opt out of basic validation; forms can also set `target="_blank"`. Pressing Enter in a single-line field activates the first enabled submit button in that form. Reset buttons restore the form's initial text, checkbox/radio state and select choice. Basic required and minlength checks are supported; maxlength is enforced in the native editor up to its 4,096 UTF-16 code-unit cap. Disabled controls and read-only text controls are supported. Disabled fieldsets disable descendant controls except controls inside their first legend. File uploads, non-default encodings and scripted form events remain unsupported.
- Number inputs accept finite decimal and exponent values. Form submission applies valid `min` and `max` limits plus the default step of 1, a positive `step`, or `step="any"`.
- Range inputs draw a native track and thumb, support pointer dragging and arrow/Page/Home/End keys, and submit values clamped to `min`/`max` and aligned to `step` unless `step="any"` is set.
- `<img src>` loads HTTP and HTTPS PNG, JPEG and GIF files through the native resource queue and draws them with WIC and Direct2D. WebP and AVIF also decode when a compatible WIC codec is installed in Windows. Static SVG is rasterized through Direct2D into a transparent bitmap, capped at 1 megapixel; SVG animation and external image references are not loaded. SVG decoding requires Windows 10 version 1703 or later. GIF currently shows its first frame. Images flow inline with text by default and can wrap with it; CSS `object-fit: fill`, `contain` and `cover` controls how a decoded image fits an explicitly sized box, with cover cropping at the centered object position. Solid backgrounds also support two-stop `linear-gradient()` values through `background` and `background-image`, with cardinal or degree directions and optional percentage stop positions. CSS background images accept one HTTP(S) `url()` through `background-image` or the URL-only `background` shorthand; block boxes and inline images repeat the decoded bitmap at its natural size through the shared resource queue and HTTP cache. URLs resolve against the document base; stylesheet-specific URL bases are not yet tracked. Multiple background layers, `background-size`, `background-position`, extra gradient stops, radial and repeating gradients remain unsupported. `<picture>` selects the first `<source>` whose media query matches and whose declared image type has an installed WIC decoder; then it applies that source's density or width-based `srcset`. If no source qualifies, the `img` source is used. Picture media queries support comma alternatives, `screen`/`all`, and `and` combinations of `min-width`/`max-width` in `px`, `em` or `rem`. Density-based `srcset` candidates use the smallest density at or above the tab's display scale (DPI × zoom), falling back to the largest candidate below it. Width descriptors use `sizes` lengths in `px` or `vw`, with the viewport width as the default; `sizes` conditions support `screen`/`all` and `and` combinations of `min-width`/`max-width` in `px`, `em` or `rem`. When viewport width or display scale changes, the parser republishes the document snapshot and the resource loader requests the newly selected candidates; completed stale image slots are reused within the per-page cap. Other media features remain pending. `loading="lazy"` defers a request until the image is within 800 CSS pixels of the viewport. Each page requests up to 8 distinct images, with 4 MiB encoded and 8 MiB decoded limits. Images use the shared HTTP cache when response headers permit.
- Supported inputs, textareas, selects and buttons can associate with a form elsewhere in the document through `form="id"`; the owning form's method, action and target apply to them.
- The select popup opens with the selected option highlighted, or the first enabled option when nothing is selected. It supports Up/Down, Home/End, Page Up/Page Down, Enter and Space. For multiple selects, arrow keys open the popup; Space or Enter toggles the highlighted option and closes it.
- Tab and Shift+Tab traverse HTTP(S) links alongside form controls in document order, wrapping at either end. Tab from the address bar enters the first page target. A focused link gets a visible outline, and Enter opens it, including `target="_blank"` links in a new tab.
- With the page focused, Up/Down scroll by a short step, Page Up/Down and Space scroll by a viewport, Shift+Space scrolls back, and Home/End go to the top or bottom. Focused select and radio controls keep their own arrow-key behavior.
- Hovering a link shows its target in the bottom-left status area. With no link under the pointer, a keyboard-focused link shows its target there instead; while loading, the area shows the network or rendering stage.
- Shift+F10 or the Context Menu key opens the native link menu for a focused link; elsewhere it opens the page menu.

Run `python tests/markup.py` after a test build for a loopback check with both network backends. It saves a Persian rendering sample in `build/markup.png`. See the [Lexbor review](patches/README.md) for the local CSS recovery patch and outstanding limitations.

Use `about:performance` to see worker PIDs, private memory, applied CPU limits and HTTP cache usage. F5 restarts a failed tab. Background workers run at lower priority. Only the offline simulator gets a 2% background CPU cap when supported by Windows job controls. Ordinary inactive tabs sleep after 45 minutes. Pinned, loading and sound-indicated tabs are exempt from the idle timeout. Window memory pressure and the six-worker limit can still evict them.

Run `./tests/resources.ps1` for a one-hour resource check or pass `-Seconds 60` for a short run. The report is written to `build/resources.csv`. The test uses an isolated profile.

## Network and downloads

Pages and downloads default to libcurl with OpenSSL and roots from the Windows certificate store. WinHTTP uses Windows Schannel. Choose **Settings → System → HTTP transport** to switch to WinHTTP. Switching clears cookies and the in-memory HTTP cache for both modes in that window and reconnects active downloads. The selection is saved when restoring a regular window. Both transports use the same download queue and cache policy.

For direct HTTPS, libcurl tries HTTP/3 over QUIC (UDP, TLS 1.3) with automatic TCP fallback to HTTP/2 or HTTP/1.1. Configured proxy routes stay on TCP. HTTP/3 uses the bundled ngtcp2 and nghttp3 libraries and works independently of the optional MsQuic runtime for DNS. Page previews accept Brotli, Zstandard, gzip and deflate. Downloads request identity encoding for byte ranges. Each libcurl pool allows up to 12 connections, 6 per host and 16 concurrent streams per HTTP/2 connection. WinHTTP enables HTTP/3 over QUIC where available and falls back to HTTP/2 or HTTP/1.1. Both transports allow TLS 1.3 with a TLS 1.2 minimum. The preview title reports the negotiated HTTP version.

The native WebSocket client in src/engine/websocket.h uses WinHTTP for ws and wss. Use it on a broker worker thread. Messages are limited to 1 MiB and connections have isolated, empty cookie stores. JavaScript bindings are pending. Each browsing mode uses a separate multi handle and a 64 KiB buffer per transfer. Cookies are partitioned by exact hostname with up to 64 hosts per mode, so sign-ins shared across subdomains may behave differently. WinHTTP reads directly into the caller's buffer and adjusts the read size to the transfer rate.

Open Settings → System to switch between system, direct and custom proxy modes, clear the session, or work offline. The toolbar counters beside the menu show hits and misses for the active tab. Click for the last 12 requests with hostname, time and cache tier. An entry reused after a conditional request returns 304 counts as a hit. The log shows 304 alongside the RAM or disk source. A changed response counts as a miss. See `about:performance` for totals on narrow windows.

Each window targets 1024 MiB including tab workers. At 512, 768, 896 and 960 MiB of private committed memory, each mode's HTTP cache drops from 64 MiB to 32, 16, 4 and 0 MiB respectively. The LRU permits 8192 entries per mode. Preview images have a 16 MiB target. Favicon bitmaps have a 48 MiB limit and toolbar fonts a 32 MiB estimated budget. SQLite page caches target 16 MiB in total. These budgets allocate on demand.

Regular windows share a persistent SQLite HTTP cache per profile, capped at 1 GiB for the database file. It stores complete public HTML previews up to 1 MiB, supported PNG/JPEG/GIF responses up to 4 MiB, and other text previews up to 64 KiB in plaintext. Private tabs bypass disk storage. Cache-Control, Age, Date and Expires govern freshness with a one-hour cap. Validation uses ETag or Last-Modified. Responses with Set-Cookie or unsupported Vary fields are excluded. For Vary: Accept-Encoding, the stored encoding list must match the request. The browser ignores shared-cache lifetimes such as s-maxage and waits for validation before reusing stale entries online. Offline mode can serve stale records unless no-cache or must-revalidate requires validation. Clear HTTP cache removes entries for the selected mode and keeps cookies.

For direct libcurl connections choose **Settings → System → DNS**. The system resolver is the default. Cloudflare DoH and AdGuard DoQ are opt-in. The provider hostname itself uses system DNS. DoQ requires an installed MsQuic v2 runtime in System32 or the .NET 10 runtime folder and UDP port 853. The build downloads pinned Microsoft MsQuic headers. An unavailable encrypted resolver fails the request. WinHTTP, WebSocket and proxied requests use their own resolution paths. The two libcurl resolver caches have 2 MiB each, retain successful lookups for 800 seconds and invalidate on route or address changes, including VPN changes.

Press Ctrl+J and choose Download URL. Select a task to pause, resume, retry or cancel it. Right-click for queue priority, speed caps and bulk actions. Three files can transfer concurrently per window. On normal close, unfinished tasks are saved with Windows user protection and restored paused with the same window. Resume uses a strong ETag and validated HTTP ranges. A changed file or a server without range support can require restarting from zero. Completed files retain a .download suffix and an Internet zone marker.

Run `./build.ps1 -TestBuild` followed by `python tests/network.py` to test both transports against a local server. Checks include interrupted downloads, changing transports during a transfer and independent concurrent reads. With OpenSSL installed it also checks rejection of an untrusted TLS certificate.

For a local HTTP/3 check, install `aioquic==1.10.0` in a Python environment and run `python tests/http3.py` after the test build. It checks a UDP-only preview and byte range, rejection of an untrusted certificate and fallback to a TCP-only server. Only the test executable can load the temporary loopback certificate.

For an optional live HTTPS check, run the test executable with `--live-https` and a fresh `BROWSER_TEST_ID`. It downloads the pinned repository thumbnail and compares it byte for byte with `intro.png` without changing the Windows trust store.

## Resource usage of the earlier offline build

| NanoByte 0.01 on Windows | Measured size |
| --- | ---: |
| RAM in use by the process (working set, including shared pages) | 24.3 MiB |
| Private committed memory | 5.6 MiB |
| NanoByte.exe on disk | 1.44 MiB |

These figures come from one snapshot of the running offline preview using PowerShell Get-Process and the size of the release executable. The two memory counters overlap. Usage varies with window size, tabs and system conditions. These historical measurements predate the current networking and rendering code.

## Build on Windows

Install Git for Windows (including Perl and sh), w64devkit, CMake and Ninja and add their bin directories to PATH. The first build uses Windows curl.exe and tar.exe to fetch and verify pinned source archives for libcurl 8.24.0, OpenSSL 3.5.10, ngtcp2 1.27.1, nghttp3 1.20.0, zlib 1.4, nghttp2 1.68.0, Brotli 1.2.0, Zstandard 1.5.7 and the pinned Lexbor snapshot. The build caches the static libraries in `build/deps`. No separate libcurl, OpenSSL, ngtcp2, nghttp3 or zlib DLL is required at runtime. [Third-party notices](THIRD_PARTY.txt) are embedded in the executable.

From PowerShell in the project directory, run the following commands.

```powershell
.\build.ps1
.\build\NanoByte.exe
```

Try Ctrl+T to open a tab, Ctrl+D to bookmark it, or enter `about:permissions` to preview the permission controls.

[راهنمای فارسی](GUIDE.fa.md)
