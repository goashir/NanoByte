"""Run after ./build.ps1 -TestBuild. No Internet connection or browser profile needed."""
from collections import Counter
from html import escape
import http.server
import os
from pathlib import Path
import struct
import subprocess
import threading
import uuid
import zlib

resume = threading.Event()
last_css_requested = threading.Event()
hits = Counter()


def png_chunk(tag, body):
    return struct.pack('>I', len(body)) + tag + body + struct.pack('>I', zlib.crc32(tag + body))


icon = (b'\x89PNG\r\n\x1a\n' + png_chunk(b'IHDR', struct.pack('>IIBBBBB', 2, 2, 8, 2, 0, 0, 0))
        + png_chunk(b'IDAT', zlib.compress((b'\x00' + b'\x43\xb5\x90' * 2) * 2)) + png_chunk(b'IEND', b''))
first = """<!doctype html><html dir=rtl lang=fa><head>
<title>آزمایش &amp; NanoByte</title><base href="/docs/a/">
<link rel="shortcut icon" href="../../mark.png">
<link rel="stylesheet" href="../base.css">
<style>
body { background-color: #f0eef8; font-family: Tahoma; color:#27345a; margin:32px }
article { background: white; margin: 24px auto; width:80%; padding:28px; border:2px solid #6c4bc1; box-sizing:border-box }
article h1 { font-size:28px; color:#4c309e }
article > p {color:#53497c} .message {color:green} #lead {color:#185346 !important; font-size:18px}
a {color:#6630b0; font-weight:bold}
</style><link rel=stylesheet href="/last.css">
<link rel=stylesheet href="/last.css#duplicate">
<link rel=stylesheet href="/redirect.css">
<link rel=stylesheet href="http://localhost:PORT/foreign.css"></head>
<body><article><h1>مرورگر نانوبایت</h1>
<p class=message id=lead style="color:blue">سلام &amp; درود، نوشته‌های فارسی با <b>قلم ضخیم</b> و متن انگلیسی.</p>
<script>bad_script()</script><div style="display:none">hidden_text</div>
<p>""".encode() + b'\xd8'
second = b'\xb3' + """ایت &#x1f680; &copy; 2026<br>بخش دوم صفحه
<p><a href="../article?q=1&amp;lang=fa">رفتن به صفحه بعد</a>
<p><a href="javascript:bad()">بدون پیوند</a>
</article>""".encode()


class Site(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        length = int(self.headers.get('Content-Length', '0'))
        raw = self.rfile.read(length)
        payload = raw.decode('ascii', errors='replace')
        if self.path == '/upload':
            from email.parser import BytesParser
            from email.policy import default
            header = self.headers.get("Content-Type", "").encode('ascii')
            message = BytesParser(policy=default).parsebytes(b'Content-Type: '+header+b'\r\n\r\n'+raw)
            parts = list(message.iter_parts())
            valid = (message.get_content_type() == "multipart/form-data" and not message.defects
                     and len(parts) == 2 and parts[0].get_param('name',header='content-disposition') == 'note'
                     and parts[0].get_payload(decode=True) == 'سلام'.encode()
                     and parts[1].get_filename() == 'fixture.bin'
                     and parts[1].get_param('name',header='content-disposition') == 'asset'
                     and parts[1].get_payload(decode=True) == b'ab\0cd\xff')
            payload = 'upload-ok' if valid else 'upload-failed'
        body = ('<html><title>POST received</title><p>POST: ' + escape(payload) + '</p></html>').encode()
        self.send_response(200)
        self.send_header('Content-Type', 'text/html; charset=UTF-8')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        hits[self.path] += 1
        mime = 'text/html; charset=UTF-8'
        status = 200
        if self.path == '/start':
            prefix = first.replace(b'PORT', str(self.server.server_port).encode())
            body = prefix + second
        elif self.path == '/docs/base.css':
            if not last_css_requested.wait(3):
                self.send_error(504)
                return
            mime, body = 'text/css; charset=utf-8', b'article h1 {color:red} :root {--accent:#147967}'
        elif self.path == '/last.css':
            last_css_requested.set()
            mime, body = 'text/css', (b'@media print{h1{display:none}}'
                                      b'@MEDIA /* screen rules */ SCREEN {'
                                      b'@supports (display:flex){.unused{display:flex}}'
                                      b'a {color:var(--accent)} h1 {font-family:Tahoma}}'
                                      b'@media screen and (max-width:1px){h1{display:none}}')
        elif self.path == '/foreign.css':
            mime, body = 'text/css', b'article h1 {padding-right:17px}'
        elif self.path == '/redirect.css':
            self.send_response(302)
            self.send_header('Location', '/styles/final.css')
            self.end_headers()
            return
        elif self.path == '/styles/final.css':
            mime, body = 'text/css', (b'article{background:white url("Tile.png") center / cover no-repeat '
                                      b'fixed padding-box content-box; background-position-x:25%}')
        elif self.path == '/sprite.svg':
            mime, body = 'image/svg+xml', (b'<svg xmlns="http://www.w3.org/2000/svg" width="70" height="420">'
                                           b'<rect y="300" width="70" height="20" fill="red"/></svg>')
        elif self.path == '/styles/Tile.png':
            mime, body = 'image/png', icon
        elif self.path in ('/missing', '/server-error'):
            status = 404 if self.path == '/missing' else 500
            body = f'<title>From site {status}</title><p>Site response {status}</p>'.encode()
        elif self.path == '/compat':
            body = (b'<style>/* @import "ignored.css"; */ @import url("extras/probe.css") screen;'
                    b'html{font-size:62.5%} .probe{font-size:1.5rem;padding:calc(1rem + 2px);'
                    b'margin-left:-.5rem}</style><link rel=stylesheet href=/limit.css><link rel=stylesheet href=/after.css>'
                    b'<body><noscript><p class=probe>fallback</p><img src=/sprite.svg></noscript>'
                    b'<svg width="32" height="24" viewBox="0 0 16 12" style="color:#00cc55">'
                    b'<g fill="currentColor"><rect width="16" height="12"/></g><script>hidden</script></svg>'
                    b'<script>hiddenScript()</script></body>')
        elif self.path == '/extras/probe.css':
            mime, body = 'text/css', (b'@charset "UTF-8"; @import "nested/inner.css" screen; @import url(hidden.css) print;'
                    b'.probe{color:#654321;font-size:42px}')
        elif self.path == '/extras/nested/inner.css':
            mime, body = 'text/css', (b'@import url(../probe.css#cycle);'
                    b'@import url(final.css);.probe{color:orange;border:3px solid red}')
        elif self.path == '/extras/nested/final.css':
            mime, body = 'text/css', b'.probe{margin-top:19px}'
        elif self.path == '/extras/hidden.css':
            mime, body = 'text/css', b'.probe{margin-top:99px!important}'
        elif self.path == '/limit.css':
            rule = b'p.probe{background-color:#123456;width:111px}'
            mime, body = 'text/css', b' ' * (6 * 1024 * 1024 - len(rule)) + rule
        elif self.path == '/after.css':
            mime, body = 'text/css', b'p.probe{width:240px}'
        elif self.path == '/body-styles':
            body = (b'<head>'+b'<link rel=stylesheet href=/head-rule.css>'*16+
                    b'</head><body><main><style>.test{width:120px}</style>'
                    b'<link rel=stylesheet href=/body-rule.css><div class=test>late</div></main></body>')
        elif self.path == '/head-rule.css':
            mime, body = 'text/css', b'.test{width:50px;color:#987654}'
        elif self.path == '/body-rule.css':
            mime, body = 'text/css', b'.test{width:213px}'
        elif self.path == '/table':
            body = ('<html dir=rtl lang=fa><style>'
                    'body{margin:24px} table{width:480px} th,td{border:1px solid #816bad;padding:8px}'
                    'th{background:#e8e2fa} td{background:#faf8ff}'
                    '</style><table><caption>جدول آزمایشی</caption>'
                    '<thead><tr><th>نام<th>وضعیت</thead>'
                    '<tbody><tr><td>نانوبایت<br>سطر دوم<td>فعال'
                    '<tr><td colspan=2>جمع‌بندی</tbody></table>'
                    '<table dir=ltr style="table-layout:fixed"><tr><td>Left<td><a href=/sizing>Right</a></table>').encode()
        elif self.path == '/typography':
            body = (b'<!doctype html><body style="font-size:20px"><h1>Title</h1>'
                    b'<h2 style="margin-bottom:5px">Section</h2>'
                    b'<p style="font-size:18px">Body</p><blockquote>Quote</blockquote>'
                    b'<dl dir=rtl><dt>Key</dt><dd>Value</dd></dl>'
                    b'<ul><li>Outer<ul><li>Inner</li></ul></li></ul></body>')
        elif self.path == '/lists':
            body = ('<html dir=rtl lang=fa><style>ul {list-style-type:square}'
                    '.quiet {list-style-type:none}</style>'
                    '<h1>فهرست آزمایشی</h1><ol start=4><li>آغاز'
                    '<ul><li>مورد تودرتو<li class=quiet>بدون نشانه</ul>'
                    '<li value=9>نهم<li>دهم</ol>'
                    '<ol reversed type=A dir=ltr><li>First<li>Second</ol>'
                    '<ol reversed dir=ltr><li>Two<li>One</ol>').encode()
        elif self.path == '/base-links':
            body = (b'<base target=_blank><base href="/section/#fragment"><base href="/ignored/">'
                    b'<a href="">Empty</a><a href=page target=_self>Self</a><a>Missing</a>'
                    b'<form action=send><button>Default</button><button formtarget=_self>Override</button></form>')
        elif self.path == '/temporal':
            body = (b'<form method=post action="/submit">'
                    b'<input name=d type=date min=2024-02-27 max=2024-03-02 step=2 value=2024-02-29 required>'
                    b'<input name=m type=month value=2024-13>'
                    b'<input name=w type=week value=2020-W53>'
                    b'<input name=t type=time min=22:00 max=02:00 step=900 value=23:30>'
                    b'<input name=l type=datetime-local step=0.001 value="2024-03-01 09:00:00.120">'
                    b'</form>')
        elif self.path == '/form-direction':
            body = (b'<form action="/original" dir=rtl>'
                    b'<input name=a dirname=a.dir value="123 &#1587;" dir=auto>'
                    b'<input name=b style="direction:ltr" dirname=b.dir>'
                    b'<textarea name=c dirname=c.dir dir=auto>123 Hello</textarea>'
                    b'<input type=tel name=t dirname=t.dir value=42>'
                    b'<input type=number name=n dirname=n.dir value=2>'
                    b'<button name=go value=first type=invalid formmethod=post formaction="/submit">Send</button>'
                    b'<button name=go value=second>Next</button></form>')
        elif self.path == '/textarea-values':
            body = b'<form method=post action="/submit"><textarea name=raw style="white-space:normal">  a  b&#13;c&#13;&#10;d  </textarea><textarea name=off wrap=off>\nx  y&amp;z</textarea><textarea name=short maxlength=3>a&#10;b</textarea><button>Send</button></form>'
        elif self.path == '/select-required':
            body = (b'<form method=post action="/submit">'
                    b'<select name=a required><option value="">Pick</select>'
                    b'<select name=b required><option>A<option selected value="">Blank</select>'
                    b'<select name=c required><optgroup label="g"><option value="">Grouped</optgroup></select>'
                    b'<select name=d multiple required><option selected value="">Multi</select>'
                    b'<select name=e size=2 required><option selected value="">List</select>'
                    b'<select name=f required><option selected disabled value=x>Locked</select>'
                    b'<select name=g required size=2><option>None</select>'
                    b'<select name=h required><option disabled value="">Pick<option>Yes</select><button>Send</button><button type=reset>Reset</button></form>')
        elif self.path == '/radio-groups':
            body = (b'<form id=f><input type=radio name=g checked><input type=radio name=g checked disabled>'
                    b'<input type=radio name=g required><input type=radio name=h disabled required>'
                    b'<input type=radio name=h><input type=radio required><input type=radio checked>'
                    b'<input type=radio checked><input type=checkbox name=g checked><input type=reset></form>'
                    b'<input type=radio name=g checked><input type=radio name=g form=f checked>')
        elif self.path == '/range-values':
            body = (b'<input type=range min=0 max=10 step=6 value=10><input type=range min=10 max=4 value=20>'
                    b'<input type=range step=4 value=3><input type=range min=0 max=1 step=.1 value=.15>'
                    b'<input type=range min=-5 max=4 step=3><input type=range min=2 max=2>'
                    b'<input type=range step=any value=.125 dir=rtl><input type=range max=.3 step=.1 value=.3>')
        elif self.path == '/input-values':
            body = (b'<input value=" a&#10;b "><input type=email multiple value=" x@y , a@b , ">'
                    b'<input type=url value=" https://a.b/&#13;x "><input type=number value="+1">'
                    b'<input type=number value="1."><input type=number value="-.5e+2">'
                    b'<input type=hidden value=" a&#10;b "><textarea>first&#10;second</textarea>')
        elif self.path == '/field-hints':
            body = (b'<style>input,textarea{color:#123456}'
                    b'input::placeholder{color:red!important;content:"WRONG"}'
                    b'#a::placeholder{color:blue}textarea::placeholder{color:currentColor}</style>'
                    b'<input id=a placeholder=Hint><textarea placeholder=Area></textarea>'
                    b'<input value=Entered placeholder=Hint>'
                    b'<input type=submit value="" aria-label=Hidden><input type=reset value="">')
        elif self.path == '/select-width':
            body = (b'<select><option>A</select>'
                    b'<select><option>A<optgroup label="Group"><option disabled label="Very long option label">B</select>'
                    b'<select style="width:90px"><option>Very long option label</select>'
                    b'<select style="position:absolute"><option>Very long option label</select>')
        elif self.path == '/forms':
            body = ('<html><form action="/submit" method=post>'
                    '<input name=q value="nanobyte">'
                    '<input name=password type=password value=secret>'
                    '<input type=checkbox name=agree value=yes checked>'
                    '<input type=radio name=choice value=one checked>'
                    '<input type=radio name=choice value=two>'
                    '<textarea name=note>first line\nsecond line</textarea>'
                    '<select name=color><option value=red selected label=Red>First<option label=Blue selected> blue </select>'
                    '<button type=submit name=go value=send>Send</button>'
                    '<textarea name=empty placeholder="Empty hint"></textarea><input type=hidden name=token value=abc>'
                    '<input type=hidden name=_charset_ value=wrong>'
                    '<input type=hidden name=special value="*~ +&#10;line">'
                    '<input type=hidden name=fa value="سلام">'
                    '</form></html>').encode()
        elif self.path == '/upload-form':
            body = ('<form action=/upload method=post enctype=text/plain>'
                    '<input name=note value="سلام">'
                    '<input type=file name=asset required value="never-open.bin">'
                    '<button type=submit formenctype=multipart/form-data>Send</button></form>').encode()
        elif self.path == '/logical':
            body = ('<style>'
                    '.sample {margin-inline:12px 26px;padding-inline-start:19px;'
                    'padding-block:3px 7px;inline-size:60%;max-inline-size:300px;'
                    'block-size:40px;text-align:end}'
                    '#right {margin-right:32px;direction:rtl}'
                    '#left {direction:ltr;margin-left:9px!important;padding-right:5%;margin-bottom:-4px}'
                    '</style><div class=sample id=right>نمونه</div>'
                    '<div class=sample id=left lang=en>Sample</div>').encode()
        elif self.path == '/flex':
            body = (
                '<style>'
                '#row {display:flex;width:300px;height:80px;gap:20px;align-items:center}'
                '#a {flex:1 1 80px;max-width:100px;height:20px;order:1}'
                '#b {flex:2 1 80px;height:30px;order:-1}'
                '#wrap {display:flex;width:150px;height:130px;flex-flow:row wrap;'
                'gap:10px 15px;align-content:space-between;align-items:flex-start}'
                '#wrap span {flex:0 0 65px;height:20px}'
                '#wrap #w3 {height:30px}'
                '#column {display:flex;flex-direction:column-reverse;width:120px;height:120px;'
                'row-gap:10px;align-items:flex-start;direction:rtl}'
                '#column span {width:40px;flex:0 0 30px}'
                '#inline {display:inline-flex;gap:5px;align-items:center}'
                '#inline span {width:30px;height:20px;flex:none}'
                '#anonymous {display:flex;width:240px;gap:8px}'
                '#fixed {flex:none;width:40px}'
                '</style><div id=row><span id=a>A</span><span id=b>B</span></div>'
                '<div id=wrap><span id=w1>1</span><span id=w2>2</span><span id=w3>3</span></div>'
                '<div id=column><span id=c1>X</span><span id=c2>Y</span></div>'
                '<div id=paragraph>Before <span id=inline><span id=i1>I</span><span id=i2>II</span></span> after</div>'
                '<div id=anonymous>Left <span id=fixed>Fixed</span> Right</div>'
            ).encode()
        elif self.path == '/position':
            body = (
                '<style>'
                '#stage {position:relative;z-index:0;width:260px;height:220px;padding:10px;border:2px solid #000;'
                'background:#eee}'
                '#relative {position:relative;left:18px;top:5px;height:30px}'
                '#absolute {position:absolute;inset:8px 16px auto 12px;height:24px;z-index:2;background:#b9defa}'
                '#after {height:20px}'
                '#weak {position:absolute;left:15px;top:65px;width:85px;height:40px;z-index:1}'
                '#nested {position:absolute;inset:0;z-index:90;background:#ffa}'
                '#cover {position:absolute;left:15px;top:65px;width:85px;height:40px;z-index:2;background:#cfa}'
                '#negative {position:absolute;left:190px;top:65px;width:40px;height:36px;z-index:-1;background:#acf}'
                '#sticky-area {height:150px;background:#eee}'
                '#lead {height:40px}'
                '#sticky {position:sticky;top:12px;height:24px;z-index:4;background:#fac}'
                '#fixed {position:fixed;right:12px;bottom:20px;width:40px;height:28px;z-index:6;background:#fcc}'
                '#hidden {position:relative;overflow:hidden;width:80px;height:25px}'
                '#fixed-in-clip {position:fixed;left:40px;top:6px;width:45px;height:18px;z-index:5;background:#faf}'
                '#inline-relative {position:relative;top:-4px;inset-inline-start:5px}'
                '#tall {height:1500px}'
                '</style><div id=stage><div id=relative>Relative</div><div id=absolute>Absolute</div>'
                '<div id=after>Flow continues</div><div id=weak><a id=nested href=/weak>Under</a></div>'
                '<a id=cover href=/front>Over</a><div id=negative></div></div>'
                '<div id=sticky-area><div id=lead></div><div id=sticky>Sticky</div></div>'
                '<div id=fixed>Fixed</div><div id=hidden><div id=fixed-in-clip>Visible</div></div>'
                '<div>Before <span id=inline-relative>inline</span> after</div><div id=tall></div>'
            ).encode()
        elif self.path in ('/fixture.woff', '/fixture.woff2'):
            body = (Path('tests/fonts') / self.path[1:]).read_bytes()
            mime = 'font/' + self.path.rsplit('.', 1)[1]
        elif self.path == '/web-fonts':
            body = (
                '<style>'
                '@font-face {font-family:TestOne;src:url(/fixture.woff) format("woff");unicode-range:U+41}'
                '@font-face {font-family:TestTwo;src:url(/fixture.woff2) format("woff2");unicode-range:U+41}'
                '#font-a {font-family:TestOne,serif} #font-b {font-family:TestTwo,sans-serif}'
                '</style><p id=font-a>A</p><p id=font-b>A</p>'
            ).encode()
        elif self.path == '/layout-core':
            body = (b'<style>#atomic {display:inline-block;width:90px;height:28px}'
                    b'#minimum {width:min-content} #maximum {width:max-content}'
                    b'#fit {width:fit-content(100px)}'
                    b'#scroll {width:200px;height:40px;overflow:auto} #inner {height:180px}'
                    b'</style><div>Before <span id=atomic>Inside</span> after</div>'
                    b'<div id=minimum>Alpha beta gamma delta</div><div id=maximum>Alpha beta gamma delta</div>'
                    b'<div id=fit>Alpha beta gamma delta</div>'
                    b'<section id=scroll><div id=inner>Scrollable</div></section>')
        elif self.path == '/responsive.css':
            body = b'#calc {color:#c02020} #responsive {row-gap:10px}'
            mime = 'text/css'
        elif self.path == '/responsive':
            body = (
                '<style>'
                '#responsive {display:grid;width:320px;grid-template-columns:1fr 2fr;'
                'grid-template-rows:40px 50px;grid-template-areas:"side main" "foot foot";gap:10px 20px}'
                '#side {grid-area:side} #main {grid-area:main} #foot {grid-area:foot}'
                '#calc {--inset:10px;width:calc((50% - var(--inset, 10px)) * 2 / 2 + 5vw);height:calc(10vh + 5px);color:#204080}'
                '#fit {display:grid;width:320px;grid-template-columns:repeat(auto-fit,minmax(100px,1fr));gap:10px}'
                '#inline-grid {display:inline-grid;grid-template-columns:24px 30px;column-gap:6px}'
                '@media screen and (max-width:620px) {'
                '#responsive {width:calc(100% - 24px);grid-template-columns:1fr;'
                'grid-template-rows:repeat(3,36px);grid-template-areas:"side" "main" "foot"}'
                ' @media (orientation:portrait) {#calc {padding-top:7px;--inset:12px}}}'
                '@media (400px <= width < 620px) and (height > 620px) {#calc {margin-left:9px}}'
                '@media print {#responsive {display:none}}'
                '</style><link rel=stylesheet href=/responsive.css media="(max-width:620px)">'
                '<main id=responsive><div id=side>Side</div><div id=main>Main</div>'
                '<div id=foot>Foot</div></main><div id=calc>Calculation</div>'
                '<section id=fit><span id=fit-a>A</span><span id=fit-b>B</span></section>'
                '<p>Before <span id=inline-grid><span>I</span><span>II</span></span> after</p>'
            ).encode()
        elif self.path == '/sizing':
            body = (b'<style>article {width:50vw;min-width:220px;max-width:300px;'
                    b'height:30vh;min-height:100px;max-height:200px;box-sizing:border-box;'
                    b'padding:12px;border:2px solid red}</style><article>Box</article>')
        elif self.path == '/image-submit':
            body = (b'<style>body{margin:0}input{display:block}</style><form method=post action=/coords>'
                    b'<input type=image name=map width=80 height=50 src=/photo.png value=ignored>'
                    b'<input type=image alt=Send width=80 height=50></form>')
        elif self.path == '/inert':
            body = (b'<form method=post action=/submit><section inert>'
                    b'<a href=/sizing tabindex=1>HiddenTarget</a>'
                    b'<p style="pointer-events:auto;user-select:text">InertText</p>'
                    b'<input name=kept value=yes><details><summary>Show</summary>Body</details>'
                    b'</section><button>Send</button><p>ActiveTarget</p></form>')
        elif self.path == '/embed-http':
            body = (b'<embed type="text/html; charset=UTF-8" src="embed-ok">'
                    b'<embed src="data:text/html,%3Cb%3EInline%3C/b%3E">'
                    b'<embed type="application/pdf" src="/frame-never">'
                    b'<embed src="/embed-deny">')
        elif self.path in ('/embed-ok', '/embed-deny'):
            body = b'<p>EmbedChild</p><script>Hidden</script>'
        elif self.path == '/object-http':
            body = (b'<object data="object-ok" type="text/html">Hidden<iframe src="/frame-never"></iframe></object>'
                    b'<object data="/object-deny">Denied</object>'
                    b'<object type="application/pdf" data="/frame-never">Unsupported</object>')
        elif self.path in ('/object-ok', '/object-deny'):
            body = b'<p>ObjectChild</p>'
        elif self.path == '/frame-http':
            body = (b'<iframe src="/frame-ok"></iframe><iframe src="/frame-deny"></iframe>'
                    b'<iframe src="/frame-policy"></iframe><iframe src="/frame-redirect"></iframe>')
        elif self.path == '/frame-ok':
            body = b'<p>NetworkChild</p><iframe src="/frame-never"></iframe>'
        elif self.path in ('/frame-deny', '/frame-policy', '/frame-never'):
            body = b'<p>ForbiddenFrame</p>'
        elif self.path == '/frame-redirect':
            status, body = 302, b''
        elif self.path == '/frame-parent-policy':
            body = b'<p>SecureParent</p><iframe src="/frame-never"></iframe>'
        elif self.path == '/frame-meta-policy':
            body = b'<meta http-equiv="Content-Security-Policy" content="frame-src &apos;none&apos;"><p>SecureParent</p><iframe src="/frame-never"></iframe>'
        elif self.path == '/frame-cross':
            body = f'<p>SecureParent</p><iframe src="http://localhost:{self.server.server_port}/frame-never"></iframe>'.encode()
        elif self.path == '/frame':
            body = (b'<title>Outer</title><iframe sandbox src="/ignored" srcdoc="'
                    b'<title>Child</title><link rel=stylesheet href=/ignored.css>'
                    b'<style>p{background-image:url(/ignored.png)}</style>'
                    b'<p><a id=inner href=/ignored>ChildLink</a></p>'
                    b'<form action=/ignored><input name=q value=child></form>'
                    b'<img src=/ignored.jpg><script>ScriptText</script>"></iframe>'
                    b'<iframe src="data:text/html;charset=UTF-8,%3Cp%3EA+B%3C/p%3E#Ignored"></iframe>'
                    b'<iframe src="data:text/html;base64,PGI%2BRW5jb2RlZDwvYj4="></iframe>'
                    b'<iframe srcdoc="" src="data:text/html,ShouldNotRender"></iframe>'
                    b'<iframe src="data:text/html;base64,invalid!"></iframe>'
                    b'<iframe src="data:text/plain,WrongMime"></iframe>'
                    b'<a href=/sizing>OuterLink</a>')
        elif self.path == '/colors':
            body = (b'<form method=post action="/submit"><input type=color name=c value="#AB35Fe">'
                    b'<input type=color name=bad value=red><input type=color name=off disabled>'
                    b'<button>Submit</button><button type=reset>Reset</button></form>')
        elif self.path == '/interactive':
            body = (b'<details open name=g><p>First body</p><summary>First</summary></details>'
                    b'<details open name=g><summary>Second</summary>Second body</details>'
                    b'<details open name=G><summary>Third</summary>Third body</details>'
                    b'<dialog open><form id=panel method=dialog><button formmethod=post>Post</button>'
                    b'<button>Close</button></form></dialog><button form=panel>Outside</button>')
        elif self.path == '/disclosure':
            body = (b'<details><summary>Show</summary><a href="/sizing">Inside</a></details>'
                    b'<img src="/photo.png#first" width="28" height="28"><img src="/photo.png#second">')
        elif self.path == '/expanded':
            body = b'<!--' + b'x' * (300*1024) + b'--><p>After the old HTML limit</p>'
        elif self.path == '/large':
            body = b'<title>Long</title><p dir=auto>' + 'سلام'.encode() + b'<p>line' * 12000 + b'<!--' + b'x' * (1024*1024) + b'-->'
        elif self.path == '/css':
            body = b"""<style>
            :root { --ink:#145879; --box:123px }
            p { color:var(--ink); width:var(--box); background:var(--missing, green);
                font:italic 700 19px/1.5 Tahoma,serif; 23oops:red; margin:5px }
            div { 2wrong:red; padding: 8px; color: red; color: blue }
            .overlay{background-image:linear-gradient(rgba(0,0,0,0),transparent),url(/mark.png)}
            </style><p>rules</p><div>second</div><div class=overlay></div>"""
        elif self.path == '/favicon.ico':
            self.send_response(204)
            self.end_headers()
            return
        elif self.path == '/continue':
            resume.set()
            body = b'ok'
        elif self.path in ('/mark.png', '/photo.png'):
            mime, body = 'image/png', icon
        elif self.path == '/docs/article?q=1&lang=fa':
            mime = 'text/html'
            body = '<meta charset=windows-1256><title>خبر</title><p>متن<p>سلام'.encode('cp1256')
        elif self.path == '/bom':
            mime = 'text/html; charset=windows-1256'
            body = b'\xef\xbb\xbf<title>UTF-8</title><p>' + 'فارسی'.encode() + b'\xff'
        elif self.path == '/unicode':
            body = ('<style>.فارسی {color:#287636} :where(#lead) {color:red}</style>'
                    '<p class=فارسی id=lead>متن</p>').encode('utf-16')
        elif self.path == '/bad-utf8':
            # Invalid leading bytes, a surrogate, an incomplete character at EOF.
            body = b'<p>A\xc0\xafB\xed\xa0\x80C\xe2\x82'
        else:
            self.send_error(404)
            return
        self.send_response(status)
        if self.path == '/frame-redirect':
            self.send_header('Location', '/frame-never')
        if self.path in ('/frame-deny', '/object-deny', '/embed-deny'):
            self.send_header('X-Frame-Options', 'DENY')
        if self.path == '/frame-policy':
            self.send_header('Content-Security-Policy', "frame-ancestors 'none'")
        if self.path == '/frame-parent-policy':
            self.send_header('Content-Security-Policy', "frame-src 'none'")
        self.send_header('Content-Type', mime)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'public, max-age=120')
        self.end_headers()
        if self.path == '/start':
            self.wfile.write(prefix)
            self.wfile.flush()
            if not resume.wait(12):
                return
            body = second
        try:
            self.wfile.write(body)
        except ConnectionError:
            if self.path != '/large':
                raise


if __name__ == '__main__':
    os.chdir(Path(__file__).resolve().parents[1])
    with http.server.ThreadingHTTPServer(('127.0.0.1', 0), Site) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = subprocess.SW_HIDE
        try:
            for backend in ('libcurl', 'WinHTTP'):
                resume.clear()
                last_css_requested.clear()
                hits.clear()
                env = dict(os.environ, BROWSER_TEST_ID=str(uuid.uuid4()))
                env.pop('NANOBYTE_TEST_WINHTTP', None)
                if backend == 'WinHTTP':
                    env['NANOBYTE_TEST_WINHTTP'] = '1'
                subprocess.run(['build/test.exe', f'--markup={server.server_port}'], timeout=40, check=True,
                               env=env, startupinfo=startup, creationflags=subprocess.CREATE_NO_WINDOW)
                assert hits['/start'] == hits['/continue'] == hits['/docs/article?q=1&lang=fa'] == 1
                assert hits['/frame-ok'] == hits['/frame-deny'] == hits['/frame-policy'] == hits['/frame-redirect'] == 1
                assert hits['/object-ok'] == hits['/object-deny'] == 1
                assert hits['/embed-ok'] == hits['/embed-deny'] == 1
                assert not hits['/frame-never']
                assert hits['/mark.png'] >= 1
                assert hits['/photo.png'] == 1
                assert hits['/missing'] == hits['/server-error'] == 1
                assert hits['/docs/base.css'] == hits['/last.css'] == hits['/large'] == 1
                assert hits['/extras/probe.css'] == 1 and not hits['/ignored.css']
                assert hits['/extras/nested/inner.css'] == hits['/extras/nested/final.css'] == 1
                assert hits['/head-rule.css'] == hits['/body-rule.css'] == 1
                assert hits['/responsive'] == hits['/responsive.css'] == 1
                assert hits['/styles/final.css'] == 1 and not hits['/Tile.png'] and hits['/foreign.css'] == 1
                print(backend, 'sandboxed HTML, CSS, streaming, favicon, RTL, links and cache checks passed')
        finally:
            resume.set()
            server.shutdown()
