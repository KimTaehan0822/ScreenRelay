"""measure.ps1 결과 요약: uploads 폴더의 presentmon.csv와 samples.csv를 측정 이름별로 정리한다.

실행: python tools/analyze.py [폴더]   (자체 검사: --self-test)
"""
import csv
import glob
import os
import re
import statistics
import sys

UPLOADS = r"C:\Users\Kimtan_StreamPC\hdr-share\uploads"
IGNORED = {"dwm.exe", "obs64.exe", "spike.exe", "screenrelay.exe", "presentmon-2.6.0-x64.exe"}


def frame_stats(times_ms):
    times = sorted(t for t in times_ms if t > 0)
    if not times:
        return None
    worst = times[int(len(times) * 0.99):] or times[-1:]  # 가장 느린 1% 프레임
    return {"frames": len(times), "avg_fps": 1000 / statistics.mean(times), "low1_fps": 1000 / statistics.mean(worst)}


def summarize_presentmon(path):
    by_app = {}
    # PresentMon CSV는 BOM으로 시작하고 열 이름이 msBetweenPresents처럼 소문자로 시작한다
    with open(path, newline="", encoding="utf-8-sig", errors="replace") as f:
        for row in csv.DictReader(f):
            app = row.get("Application", "")
            by_app.setdefault(app.lower(), []).append(row)
    lines = []
    games = {a: r for a, r in by_app.items() if a not in IGNORED}
    if games:
        app, rows = max(games.items(), key=lambda item: len(item[1]))
        s = frame_stats(float(r["msBetweenPresents"]) for r in rows if r.get("msBetweenPresents"))
        if s:
            lines.append(f"  게임 {app}: 평균 {s['avg_fps']:.1f} FPS, 1% Low {s['low1_fps']:.1f} FPS ({s['frames']}프레임)")
    for app in ("spike.exe", "obs64.exe", "screenrelay.exe"):
        chains = {}
        for r in by_app.get(app, []):
            chains.setdefault(r.get("SwapChainAddress"), []).append(r)
        for chain, rows in chains.items():  # OBS는 미리보기와 프로젝터가 서로 다른 스왑체인이다
            shown = [float(r["msBetweenDisplayChange"]) for r in rows if r.get("msBetweenDisplayChange") not in (None, "", "NA")]
            dropped = sum(1 for r in rows if r.get("Dropped") == "1")
            s = frame_stats(shown)
            if s and s["frames"] > 100:
                lines.append(f"  출력 {app} {chain}: 평균 {s['avg_fps']:.1f} FPS, 1% Low {s['low1_fps']:.1f} FPS, 드랍 {dropped}/{len(rows)}")
    return lines or ["  PresentMon 기록에서 프레임을 찾지 못했습니다"]


def summarize_samples(path):
    with open(path, newline="", encoding="utf-8-sig") as f:
        rows = list(csv.DictReader(f))
    lines = []
    for column in ("cpu_total", "gpu_3d", "obs_cpu", "obs_mem_mb", "spike_cpu", "spike_mem_mb", "relay_cpu", "relay_mem_mb"):
        values = [float(r[column]) for r in rows if r.get(column) not in (None, "")]
        if values:
            lines.append(f"  {column}: 평균 {statistics.mean(values):.1f}, 최대 {max(values):.1f}")
    return lines


def main(folder):
    # 업로드된 파일(날짜-이름-시각-종류)과 게임컴에서 복사해 온 결과 폴더(measure-이름-시각/종류)를 모두 읽는다
    paths = glob.glob(os.path.join(folder, "*")) + glob.glob(os.path.join(folder, "measure-*", "*"))
    for path in sorted(paths):
        name = os.path.basename(path)
        match = re.match(r"\d{8}-\d{6}-(.+)-(\d{8}-\d{6})-(presentmon\.csv|samples\.csv|spike\.log|stats\.log)$", name)
        if not match:
            parent = re.match(r"measure-(.+)-(\d{8}-\d{6})$", os.path.basename(os.path.dirname(path)))
            if not parent or name not in ("presentmon.csv", "samples.csv", "spike.log", "stats.log"):
                continue
            match = re.match(r"(.+)\|(.+)\|(.+)", f"{parent.group(1)}|{parent.group(2)}|{name}")
        label, stamp, kind = match.groups()
        print(f"[{label} {stamp}] {kind}")
        if kind == "presentmon.csv":
            print("\n".join(summarize_presentmon(path)))
        elif kind == "samples.csv":
            print("\n".join(summarize_samples(path)))
        else:
            with open(path, encoding="utf-8", errors="replace") as f:
                tail = [line.rstrip() for line in f if line.strip()][-5:]
            print("\n".join("  " + line for line in tail))


def self_test():
    s = frame_stats([10.0] * 99 + [100.0])
    assert s["frames"] == 100 and round(s["avg_fps"], 1) == 91.7 and round(s["low1_fps"], 1) == 10.0
    assert frame_stats([]) is None and frame_stats([0, -1]) is None
    print("self-test ok")


if __name__ == "__main__":
    if "--self-test" in sys.argv:
        self_test()
    else:
        main(sys.argv[1] if len(sys.argv) > 1 else UPLOADS)
