"""Compare the native test renderer with script-free Firefox and Chromium.

Run after build.ps1 -TestBuild. Requires Pillow and Playwright with both engines.
Reports are diagnostic. Only the flat-color control must match exactly.
"""
import argparse
import http.server
import json
import os
from pathlib import Path
import subprocess
import threading
import uuid

from PIL import Image, ImageChops
from playwright.sync_api import sync_playwright
from markup import Site

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build' / 'comparison'
CASES = ('control', 'compat', 'table', 'lists', 'flex', 'position', 'responsive', 'forms')


class Handler(Site):
    def do_GET(self):
        if self.path == '/fixture':
            if self.server.case == 'control':
                page = (b'<!doctype html><style>body{margin:0;background-color:white}'
                        b'div{width:128px;height:80px;background-color:#336699}</style>'
                        b'<noscript><div></div></noscript><script>document.body.remove()</script>')
                self.send_response(200)
                self.send_header('Content-Type', 'text/html')
                self.send_header('Content-Length', str(len(page)))
                self.end_headers()
                self.wfile.write(page)
                return
            self.path = '/' + self.server.case
        super().do_GET()


def compare(server, case, browsers):
    server.case = case
    port = server.server_port
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    subprocess.run(['build/test.exe', f'--compare={port}'], timeout=25, check=True,
                   env=dict(os.environ, BROWSER_TEST_ID=str(uuid.uuid4())), startupinfo=startup,
                   creationflags=subprocess.CREATE_NO_WINDOW)
    width, top, bottom, dpi, limited = map(int, Path('build/comparison.txt').read_text().split())
    if limited:
        raise RuntimeError(f'{case} truncated')
    native = Image.open('build/comparison.png').convert('RGB').crop((0, top, width, bottom))
    native.save(OUT / f'{case}-native.png')
    result = dict(case=case, pixels=native.size, dpi=dpi)
    for name, browser in browsers.items():
        viewport = dict(width=round(width*96/dpi), height=round((bottom-top)*96/dpi))
        page = browser.new_page(java_script_enabled=False, viewport=viewport, device_scale_factor=dpi/96)
        try:
            path = OUT / f'{case}-{name}.png'
            response = page.goto(f'http://127.0.0.1:{port}/fixture')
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
                                above16=sum(histogram[17:]))
        finally:
            page.close()
    return result


if __name__ == '__main__':
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('--case', choices=CASES, action='append')
    selected = args.parse_args().case or CASES
    os.chdir(ROOT)
    OUT.mkdir(parents=True, exist_ok=True)
    with http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler) as server, sync_playwright() as pw:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            browsers = {name: getattr(pw, name).launch(executable_path=os.getenv('NANOBYTE_' + name.upper())) for name in ('firefox', 'chromium')}
            rows = []
            for case in selected:
                rows.append(compare(server, case, browsers))
                print(rows[-1], flush=True)
                (OUT / 'report.json').write_text(json.dumps(rows, indent=2))
            if any(row[name]['changed'] for row in rows if row['case']=='control' for name in browsers):
                raise SystemExit('Flat-color reference mismatch')
        finally:
            server.shutdown()
