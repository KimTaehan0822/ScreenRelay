"""테스트하는 동안에만 켜는 파일 주고받기 페이지. 게임컴 브라우저에서 빌드를 받고 로그를 올린다.

실행: python tools/share_server.py   (자체 검사: --self-test)
"""
import html
import os
import re
import sys
import time
import urllib.parse
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer

SHARE = r"C:\Users\Kimtan_StreamPC\hdr-share"
UPLOADS = os.path.join(SHARE, "uploads")
MAX_UPLOAD = 200 * 1024 * 1024
PORT = 8000

PAGE = """<!doctype html><html lang="ko"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1"><title>hdr-mirror 파일</title>
<style>body{{font-family:sans-serif;max-width:720px;margin:24px auto;padding:0 16px}}li{{margin:6px 0}}</style>
<h1>hdr-mirror 파일 주고받기</h1>
<h2>시험 순서</h2><ol>
<li>아래 파일 4개(spike.exe, measure.bat, measure.ps1, PresentMon)를 받아 게임컴의 같은 폴더(예: C:\\spike)에 넣습니다. 새 버전이 올라오면 다시 받아 덮어씁니다.</li>
<li>게임을 <b>테두리 없는 창</b>으로 켜고, GPU 사용률이 80% 정도가 되도록 FPS 상한을 겁니다.</li>
<li>측정할 구성을 켭니다.
 <ul><li><b>OBS 프로젝터:</b> 게임컴 OBS 프로젝터를 평소처럼 켭니다.</li>
 <li><b>WGC / DDA:</b> 게임컴 OBS를 끄고 spike.exe를 더블클릭합니다. 묻는 번호는 그냥 Enter로 추천값을 쓰되, 목록에서 이름을 보고 게임 모니터와 캡처보드 번호가 맞는지 확인합니다. 방식은 1=WGC, 2=DDA입니다. 창은 측정이 끝날 때까지 닫지 않습니다.</li></ul></li>
<li>송출컴 OBS에서 캡처보드 화면이 게임 화면으로 바뀌었는지 봅니다. 바탕화면만 보이면 측정하지 말고 spike 창의 내용을 알려 주세요.</li>
<li>measure.bat를 더블클릭하고 같은 구성 번호(1=OBS, 2=WGC, 3=DDA)를 입력합니다. 관리자 허용 창에서 <b>예</b>를 누릅니다.</li>
<li>10초 안에 <b>게임 화면으로 돌아가 게임을 계속 진행</b>합니다. 알트탭 상태로 두면 게임 FPS가 낮게 측정됩니다.</li>
<li>같은 때에 송출컴 OBS에서 60초 녹화를 합니다.</li>
<li>측정 창에 "완료"가 나오면 결과는 자동으로 올라갑니다. 구성 3개를 모두 측정합니다.</li>
</ol>
<h2>받기 (송출컴 → 게임컴)</h2><ul>{files}</ul>
<h2>올리기 (게임컴 → 송출컴)</h2>
<input type="file" id="picker" multiple> <button onclick="upload()">올리기</button><p id="status"></p>
<h3>올린 파일</h3><ul>{uploads}</ul>
<script>
async function upload() {{
  const status = document.getElementById("status");
  for (const file of document.getElementById("picker").files) {{
    status.textContent = file.name + " 올리는 중...";
    const response = await fetch("/upload?name=" + encodeURIComponent(file.name), {{method: "POST", body: file}});
    if (!response.ok) {{ status.textContent = "실패: " + await response.text(); return; }}
  }}
  status.textContent = "완료";
  setTimeout(() => location.reload(), 800);
}}
</script></html>"""


def safe_name(name):
    # 경로 조작을 막고 파일 이름만 남긴다
    name = os.path.basename(name.replace("\\", "/"))
    name = re.sub(r"[^\w.\- ]", "_", name).strip(" .")
    return name or "upload"


def links(folder, prefix):
    names = sorted((n for n in os.listdir(folder) if os.path.isfile(os.path.join(folder, n))), reverse=prefix != "/")
    items = [f'<li><a href="{prefix}{urllib.parse.quote(n)}">{html.escape(n)}</a></li>' for n in names]
    return "".join(items) or "<li>없음</li>"


class Handler(SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=SHARE, **kwargs)

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")  # 같은 이름의 새 빌드를 받을 때 예전 파일이 나오지 않게 한다
        super().end_headers()

    def do_GET(self):
        if self.path not in ("/", "/index.html"):
            return super().do_GET()
        body = PAGE.format(files=links(SHARE, "/"), uploads=links(UPLOADS, "/uploads/")).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        url = urllib.parse.urlparse(self.path)
        if url.path != "/upload":
            return self.reply(404, "없는 주소입니다")
        try:
            length = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            return self.reply(400, "잘못된 요청")
        if length <= 0 or length > MAX_UPLOAD:
            return self.reply(413, "파일이 비어 있거나 200MB를 넘습니다")
        name = urllib.parse.parse_qs(url.query).get("name", [""])[0]
        target = os.path.join(UPLOADS, time.strftime("%Y%m%d-%H%M%S-") + safe_name(name))
        with open(target, "wb") as out:
            remaining = length
            while remaining:
                chunk = self.rfile.read(min(remaining, 1024 * 1024))
                if not chunk:
                    break
                out.write(chunk)
                remaining -= len(chunk)
        if remaining:
            os.remove(target)  # 중간에 끊긴 파일은 남기지 않는다
            return self.reply(400, "업로드가 중간에 끊겼습니다")
        self.reply(200, "ok")

    def reply(self, code, text):
        # send_error는 메시지를 latin-1 상태 줄에 넣어 한국어에서 연결이 끊기므로 본문으로 보낸다
        body = text.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def self_test():
    assert safe_name("spike.log") == "spike.log"
    assert safe_name(r"..\..\Windows\evil.exe") == "evil.exe"
    assert safe_name("../../etc/passwd") == "passwd"
    assert safe_name("화면 캡처 1.png") == "화면 캡처 1.png"
    assert safe_name('a<b>:"c".txt') == "a_b___c_.txt"
    assert safe_name("..") == "upload"
    assert safe_name("") == "upload"
    print("self-test ok")


if __name__ == "__main__":
    if "--self-test" in sys.argv:
        self_test()
        sys.exit(0)
    os.makedirs(UPLOADS, exist_ok=True)
    print(f"http://0.0.0.0:{PORT} 에서 {SHARE} 를 공유합니다. 끄려면 Ctrl+C", flush=True)
    ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()
