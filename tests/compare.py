"""Compare the native test renderer with script-free Firefox and Chromium.

Run after build.ps1 -TestBuild. Requires Pillow and Playwright with both engines.
Reports are diagnostic. Deterministic, text-free fixtures must match exactly.
"""
import argparse
from collections import Counter
import re
import hashlib
import http.server
import json
import os
from pathlib import Path
import subprocess
import threading
import uuid

from PIL import Image, ImageChops, ImageStat
from playwright.sync_api import Error as BrowserError, sync_playwright
from markup import Site

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build' / 'comparison'
CASES = ('control', 'compat', 'table', 'typography', 'lists', 'flex', 'position', 'responsive', 'forms', 'rtl-grid', 'rounded', 'nested', 'margins', 'media', 'semantics', 'embedded', 'gauges', 'frame', 'frame-sizing', 'object-html', 'paragraph-images', 'vertical-images')


WIKI = ('wikipedia', 'wiki-pc', 'wiki-en', 'wiki-fa')
SITES = WIKI + ('zoomit', 'digiato', 'github', 'mdn', 'stackoverflow', 'nobatinjast', 'wordpress')


class Handler(Site):
    def do_GET(self):
        if self.path == '/bands.png':
            from io import BytesIO
            bands = Image.new('RGB', (160, 80), 'red')
            bands.paste('blue', (80, 0, 160, 80))
            data = BytesIO()
            bands.save(data, format='PNG')
            self.send_response(200)
            self.send_header('Content-Type', 'image/png')
            self.send_header('Content-Length', str(data.tell()))
            self.end_headers()
            self.wfile.write(data.getvalue())
            return
        if self.path == '/fixture':
            if self.server.case == 'semantics':
                page = b'''<!doctype html><meta charset=utf-8>
                    <hgroup><h2>Heading</h2><p>Subtitle</p></hgroup>
                    <datalist id=choices><option>Suggestion</option></datalist>
                    <dialog>ClosedDialog</dialog><template>Inert</template>
                    <address>Contact</address><p><cite>Book</cite> <dfn>Term</dfn> <var>Value</var>
                    <kbd>Enter</kbd> <samp>Output</samp> <mark>Result</mark> <small>Note</small>
                    <abbr title="Hypertext">HTML</abbr> <ins>Added</ins> <del>Removed</del>
                    <s>Old</s> H<sub>2</sub>O x<sup>2</sup> long<wbr>word</p>
                    <dialog open>OpenDialog</dialog>'''
            elif self.server.case == 'vertical-images':
                page = (b'<!doctype html><style>body{margin:0}p{margin:0;font:16px Arial;line-height:32px}'
                        b'img{width:24px;height:12px}.t{vertical-align:top}.b{vertical-align:bottom}'
                        b'.big{height:60px}</style>'
                        b'<p><img class=t src="/bands.png"><img class=b src="/bands.png">Hello</p>'
                        b'<p><img class="big t" src="/bands.png"><img class=b src="/bands.png">Top</p>'
                        b'<p><img class=t src="/bands.png"><img class="big b" src="/bands.png">Bottom</p>'
                        b'<p><img class=b src="/bands.png"></p><p><img class=t src="/bands.png"></p>')
            elif self.server.case == 'paragraph-images':
                page = (b'<!doctype html><style>body{margin:0}p{margin:0;width:80px;font:16px Arial;line-height:20px}'
                        b'img{vertical-align:top}.small{max-width:100%}'
                        b'.fit{display:block;width:200px;height:100px;object-fit:scale-down;background:#ddd}'
                        b'.crop{display:block;width:60px;height:40px;object-fit:none;object-position:right center}'
                        b'</style><p><img src="/bands.png"></p><p><img class=small src="/bands.png"></p>'
                        b'<img class=fit src="/bands.png"><img class=crop src="/bands.png">'
                        b'<p>Text before <img class=small src="/bands.png"> after</p>')
            elif self.server.case == 'object-html':
                page = b'''<!doctype html><style>
                    body{margin:0}object{display:block;width:120px;height:60px}
                </style><object type="text/html" data="data:text/html,%3Cb%3EChild%3C/b%3E">
                    Hidden</object>
                <object type="application/x-unknown">Fallback
                    <object data="data:text/html,%3Cp%3ENested%3C/p%3E">HiddenNested</object>
                </object>'''
            elif self.server.case == 'frame-sizing':
                page = b'''<!doctype html><style>
                    body{margin:0} iframe{display:block;border:0;width:auto;height:auto}
                    #wide{width:calc(100px + 20px)}
                    #short{height:40px}
                    #ratio{width:120px;aspect-ratio:3/1}
                    div{height:20px;background:#cc8844}
                </style><iframe id=wide width=70 height=50 sandbox srcdoc="
                    <style>body{margin:0;height:100vh;background:red}
                    @media (width:120px) and (height:150px){body{background:#336699}}</style>"></iframe>
                    <iframe id=short width=80 sandbox srcdoc="<style>body{margin:0;height:100vh;background:#336699}</style>"></iframe>
                    <iframe id=ratio sandbox srcdoc="<style>body{margin:0;height:100vh;background:#336699}</style>"></iframe><div></div>'''
            elif self.server.case == 'frame':
                page = b'''<!doctype html><style>
                    body{margin:0} iframe{display:block;border:none}
                    div{height:30px;background:#cc8844}
                </style><iframe width="180" height="70" sandbox srcdoc="
                    <style>body{margin:0}div{background:red;height:110px}
                    @media (max-width:200px){div{background:#336699}}</style>
                    <div>Child<script>HiddenScript</script></div>">Fallback</iframe>
                    <div>Parent</div>'''
            elif self.server.case == 'gauges':
                page = b'''<!doctype html><style>
                    body{margin:0}progress,meter{display:block;width:100px;height:20px}
                </style><progress max=200 value=50>ProgressFallback</progress>
                <meter dir=rtl min=10 max=30 low=12 high=16 optimum=11 value=20>MeterFallback</meter>
                <progress></progress>'''
            elif self.server.case == 'embedded':
                page = b'''<!doctype html><style>
                    body{margin:0}main{width:160px}video,img{display:block}
                </style><main><video width=80 height=80 poster="/styles/Tile.png#preview">
                    <source src="unused.mp4" type="video/mp4">HiddenPosterText</video>
                    <img width="50%" height=40 src="/styles/Tile.png">
                    <object type="application/x-unknown"><b>Fallback</b></object></main>'''
            elif self.server.case == 'nested':
                page = b'''<!doctype html><style>
                    body{margin:0;background:white}
                    main{display:grid;grid-template-columns:160px 1fr;gap:16px;padding:12px}
                    section{display:flex;align-items:center;gap:12px;height:120px}
                    div{height:60px;background:#336699;flex:1}
                    div+div{height:80px;background:#cc8844;flex:2}
                    @media(max-width:600px){main{grid-template-columns:1fr}aside{display:none}}
                </style><main><aside></aside><section><div></div><div></div></section></main>'''
            elif self.server.case == 'margins':
                page = b'''<!doctype html><style>
                    body{margin:8px;background:white}
                    main{margin:16px 0}
                    div{height:40px;margin:32px 0 24px;background:#336699}
                    section{height:40px;margin-top:12px;background:#cc8844}
                </style><main><div></div></main><section></section>'''
            elif self.server.case == 'media':
                page = b'''<!doctype html><style>
                    body{margin:0;background:white}
                    main{width:160px;height:80px;background:#336699 url(/styles/Tile.png) center / 40px 40px no-repeat}
                    img{display:block;width:70px;height:420px}
                </style><main></main><img src="/sprite.svg">'''
            elif self.server.case == 'rounded':
                page = b'''<!doctype html><style>
                    body{margin:0;background:white}
                    main{width:160px;height:120px;overflow:hidden;border-radius:32px}
                    div{height:160px;background-color:#336699}
                </style><main><div></div></main>'''
            elif self.server.case == 'rtl-grid':
                page = b'''<!doctype html><meta charset="utf-8"><style>
                    body{margin:0;background:white}
                    main{direction:rtl;display:grid;grid-template-columns:1fr 2fr;gap:12px}
                    div{height:80px;background-color:#336699}
                    div+div{background-color:#cc8844}
                    @media(max-width:600px){main{grid-template-columns:1fr}}
                </style><main><div></div><div></div></main>'''
            elif self.server.case == 'control':
                page = (b'<!doctype html><style>body{margin:0;background-color:white}'
                        b'div{width:128px;height:80px;background-color:#336699}</style>'
                        b'<noscript><div></div></noscript><script>document.body.remove()</script>')
            else:
                self.path = '/' + self.server.case
                return super().do_GET()
            self.send_response(200)
            self.send_header('Content-Type', 'text/html')
            self.send_header('Content-Length', str(len(page)))
            self.end_headers()
            self.wfile.write(page)
            return
        super().do_GET()


def swatches(image):
    bounds = {}
    for color in ((51, 102, 153), (204, 136, 68)):
        diff = ImageChops.difference(image, Image.new('RGB', image.size, color))
        r, g, b = diff.split()
        mask = ImageChops.lighter(r, ImageChops.lighter(g, b)).point(lambda c: 255 if c == 0 else 0)
        bounds[bytes(color).hex()] = mask.getbbox()
    return bounds


def luminance_deviation(image):
    return round(ImageStat.Stat(image.convert('L')).stddev[0] / 255, 6)


def suspected_blank(native, references):
    # Require two informative references so sparse pages are not failures.
    return (len(references) >= 2 and min(references) >= 0.025
            and native < min(0.025, min(references) / 4))


def check_vertical_images(image, dpi):
    # Check both edges of each colored band, away from antialiased boundaries.
    for x, bands in [(4, [(0, 12), (32, 104), (172, 196)]), (28, [(20, 32), (80, 152)])]:
        for y in range(2, 214, 4):
            expected = any(top <= y < bottom for top, bottom in bands)
            red = image.getpixel((round(x*dpi/96), round(y*dpi/96))) == (255, 0, 0)
            if red != expected:
                raise RuntimeError(f'Inline image alignment mismatch at {(x, y)}')


def check_paragraph_images(image, dpi):
    red, blue, gray, white = (255, 0, 0), (0, 0, 255), (221, 221, 221), (255, 255, 255)
    for x, y, expected in [(140, 40, blue), (165, 40, white), (65, 95, blue), (90, 95, white),
                           (10, 160, gray), (25, 160, red), (175, 160, blue), (190, 160, gray),
                           (5, 245, blue), (65, 245, white), (20, 282, red), (60, 317, blue),
                           (60, 323, white)]:
        if image.getpixel((round(x*dpi/96), round(y*dpi/96))) != expected:
            raise RuntimeError(f'Paragraph image sizing, fit or wrap mismatch at {(x, y)}')


def check_frame_sizing(image, dpi):
    for x, y, color in [(110, 145, 0x336699), (130, 145, 0xffffff),
                        (290, 175, 0x336699), (110, 220, 0x336699),
                        (130, 220, 0xffffff), (10, 240, 0xcc8844)]:
        if image.getpixel((round(x*dpi/96), round(y*dpi/96))) != tuple(color.to_bytes(3, 'big')):
            raise RuntimeError(f'Unexpected iframe dimensions or media query at {(x, y)}')


def words(text):
    return Counter(re.findall(r'\w+', text.casefold()))


def compare(server, case, browsers, preset, backend, binary):
    server.case = case
    port = server.server_port
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    live = case in SITES
    target = case if live else port
    status = Path('build/comparison-error.txt')
    status.unlink(missing_ok=True)
    env = dict(os.environ, BROWSER_TEST_ID=str(uuid.uuid4()), NANOBYTE_VIEWPORT=preset,
               NANOBYTE_COMPARE_SOURCE='1' if live else '0')
    env.pop('NANOBYTE_TEST_WINHTTP', None)
    if backend == 'winhttp':
        env['NANOBYTE_TEST_WINHTTP'] = '1'
    proc = subprocess.run(['build/test.exe', f'--compare={target}'], timeout=85 if live else 25,
                   env=env, startupinfo=startup,
                   creationflags=subprocess.CREATE_NO_WINDOW)
    if proc.returncode:
        reason = status.read_text(encoding='utf8') if status.exists() else f'native exit {proc.returncode}'
        raise RuntimeError(reason)
    width, top, bottom, dpi, limited, pending, images = map(int, Path('build/comparison.txt').read_text().split())
    if limited:
        metrics = Path('build/comparison-layout.txt').read_text().splitlines()[0]
        raise RuntimeError(f'{case} truncated ({metrics})')
    (OUT / f'{case}-layout.txt').write_bytes(Path('build/comparison-layout.txt').read_bytes())
    native = Image.open('build/comparison.png').convert('RGB').crop((0, top, width, bottom))
    native.save(OUT / f'{case}-native.png')
    if case == 'rounded':
        for x, y, color in [(3, 3, 0xffffff), (80, 60, 0x336699), (156, 116, 0xffffff)]:
            if native.getpixel((round(x*dpi/96), round(y*dpi/96))) != tuple(color.to_bytes(3, 'big')):
                raise RuntimeError('Rounded overflow clip mismatch')
    result = dict(case=case, pixels=native.size, native_luma_sigma=luminance_deviation(native),
                  dpi=dpi, pending=bool(pending), images=images)
    if case in ('rtl-grid', 'nested', 'margins', 'media'):
        result['native_bounds'] = swatches(native)
    text_path = Path('build/comparison-text.txt')
    native_words = words(text_path.read_text(encoding='utf8'))
    if case == 'object-html' and native_words != Counter(child=1, fallback=1, nested=1):
        raise RuntimeError(f'Unexpected object fallback text: {native_words}')
    if case == 'vertical-images':
        check_vertical_images(native, dpi)
    if case == 'paragraph-images':
        check_paragraph_images(native, dpi)
    if case == 'frame-sizing':
        check_frame_sizing(native, dpi)
    if case == 'frame':
        if native_words != Counter(child=1, parent=1):
            raise RuntimeError(f'Unexpected frame text: {native_words}')
        for x, y, color in [(95,45,0x336699), (185,45,0xffffff), (95,85,0xcc8844), (95,105,0xffffff)]:
            if native.getpixel((round(x*dpi/96), round(y*dpi/96))) != tuple(color.to_bytes(3, 'big')):
                raise RuntimeError(f'Frame clip or cascade mismatch at {(x, y)}')
    if case == 'gauges':
        if native_words:
            raise RuntimeError('Gauge fallback text must be hidden')
        for x, y, color in [(10,10,0x176bd1), (35,10,0xe6e8ed), (25,30,0xe6e8ed),
                            (75,30,0xbd2525), (50,50,0x176bd1)]:
            if native.getpixel((round(x*dpi/96), round(y*dpi/96))) != tuple(color.to_bytes(3, 'big')):
                raise RuntimeError(f'Unexpected gauge fill at {(x, y)}')
    if case == 'embedded':
        if 'fallback' not in native_words or 'hiddenpostertext' in native_words:
            raise RuntimeError(f'Unexpected embedded fallback: {native_words}')
        for x, y in ((40, 40), (75, 100), (90, 100)):
            green = native.getpixel((round(x*dpi/96), round(y*dpi/96))) == (67, 181, 144)
            if green != (x < 80):
                raise RuntimeError(f'Unexpected poster or image dimensions at {(x, y)}')
    if case == 'semantics':
        if not any(rgb == (255, 255, 0) for _, rgb in native.getcolors(native.width * native.height)):
            raise RuntimeError('Missing default mark highlight')
        hidden = {'suggestion', 'closeddialog', 'inert'}
        visible = {'heading', 'subtitle', 'contact', 'book', 'term', 'value', 'enter',
                   'output', 'result', 'note', 'html', 'added', 'removed', 'old', 'opendialog'}
        if hidden.intersection(native_words) or visible.difference(native_words):
            raise RuntimeError(f'Unexpected HTML visibility: {native_words}')
    text_path.unlink()
    result.update(viewport=preset, backend=backend, binary_sha256=binary,
                  native_words=sum(native_words.values()))
    header = (OUT / f'{case}-layout.txt').read_text().splitlines()[0].split()
    result['native_metrics'] = dict(zip(header[::2], map(int, header[1::2])))
    url = f'http://127.0.0.1:{port}/fixture'
    if live:
        url, mime = Path('build/comparison-source.txt').read_text(encoding='utf8').splitlines()
        source = Path('build/comparison.html.bin').read_bytes()
        result.update(url=url, html_sha256=hashlib.sha256(source).hexdigest())
    for name, browser in browsers.items():
        viewport = dict(width=round(width*96/dpi), height=round((bottom-top)*96/dpi))
        page = browser.new_page(java_script_enabled=False, viewport=viewport, device_scale_factor=dpi/96)
        resources = Counter()
        page.on('response', lambda response: resources.update([response.request.resource_type]))
        page.on('requestfailed', lambda request: resources.update(['failed']))
        try:
            path = OUT / f'{case}-{name}.png'
            if live:
                # Replay NanoByte's exact response at its original URL. CSS and images
                # are fetched separately, so a pixel difference is diagnostic only.
                page.route(url, lambda route: route.fulfill(body=source, content_type=mime), times=1)
            response = page.goto(url, timeout=25000)
            if response.status != 200:
                raise RuntimeError(f'{case} returned {response.status}')
            page.screenshot(path=str(path))
            reference = Image.open(path).convert('RGB')
            if reference.size != native.size:
                raise RuntimeError(f'{case} viewport mismatch: {reference.size} vs {native.size}')
            diff = ImageChops.difference(native, reference)
            diff.save(OUT / f'{case}-{name}-diff.png')
            red, green, blue = diff.split()
            histogram = ImageChops.lighter(red, ImageChops.lighter(green, blue)).histogram()
            result[name] = dict(version=browser.version, changed=sum(histogram[1:]),
                                above16=sum(histogram[17:]), luma_sigma=luminance_deviation(reference),
                                fraction_above16=sum(histogram[17:]) / (reference.width * reference.height))
            body = page.locator('body')
            reference_words = words(body.inner_text(timeout=3000))
            result[name].update(resources=dict(resources), body_box=body.bounding_box(timeout=3000),
                                words=sum(reference_words.values()),
                                missing_words=sum((reference_words-native_words).values()),
                                extra_words=sum((native_words-reference_words).values()))
            if case in ('rtl-grid', 'nested', 'margins', 'media'):
                result[name]['bounds'] = swatches(reference)
        except BrowserError as exc:
            if not live:
                raise
            result[name] = dict(error=str(exc).splitlines()[0])
        finally:
            page.close()
    result['suspected_blank'] = suspected_blank(
        result['native_luma_sigma'], [result[name].get('luma_sigma', 0) for name in browsers])
    return result


if __name__ == '__main__':
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('--case', choices=CASES, action='append')
    args.add_argument('--live', choices=SITES + ('wiki', 'all'), action='append',
                      help='Opt in to public HTTPS test pages and their live subresources')
    args.add_argument('--viewport', choices=('standard', 'narrow', 'wide'), default='standard')
    args.add_argument('--backend', choices=('curl', 'winhttp'), default='curl')
    options = args.parse_args()
    if options.backend == 'winhttp':
        OUT = OUT / options.backend
    binary = hashlib.sha256((ROOT / 'build/test.exe').read_bytes()).hexdigest()
    if options.viewport != 'standard':
        OUT = OUT / options.viewport
    online = options.live or []
    if 'wiki' in online:
        online = list(dict.fromkeys([site for site in online if site != 'wiki'] + list(WIKI)))
    selected = (options.case or []) + list(SITES if 'all' in online else online) or CASES
    os.chdir(ROOT)
    OUT.mkdir(parents=True, exist_ok=True)
    with http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler) as server, sync_playwright() as pw:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            browsers = {name: getattr(pw, name).launch(executable_path=os.getenv('NANOBYTE_' + name.upper())) for name in ('firefox', 'chromium')}
            rows = []
            for case in selected:
                try:
                    rows.append(compare(server, case, browsers, options.viewport, options.backend, binary))
                except (RuntimeError, subprocess.TimeoutExpired) as exc:
                    if case not in SITES:
                        raise
                    rows.append(dict(case=case, error=str(exc)))
                print(rows[-1], flush=True)
                (OUT / ('live.json' if online else 'report.json')).write_text(json.dumps(rows, indent=2))
            if any('error' in row or any('error' in row[name] for name in browsers) for row in rows):
                raise SystemExit('Some pages could not be compared. See live.json.')
            blanks = [row['case'] for row in rows if row['case'] in CASES and row['suspected_blank']]
            if blanks:
                raise SystemExit('Suspected blank render in ' + ', '.join(blanks))
            exact = {'control', 'nested', 'margins', 'rtl-grid', 'media'}
            mismatches = [f"{row['case']}/{name}" for row in rows if row['case'] in exact
                          for name in browsers if row[name]['changed']]
            if mismatches:
                raise SystemExit('Visual reference mismatch in ' + ', '.join(mismatches))
        finally:
            server.shutdown()
