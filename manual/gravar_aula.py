"""Grava o vídeo de uma aula do manual no Studio aberto numa tela virtual.

Uso: DISPLAY=:77 python3 gravar_aula.py <id da aula> <pasta de trabalho>
As falas vêm do manual.json (cenas da aula) e as ações, de acoes/<id>.json:
  {"antes": [ações], "cenas": [[ações da cena 1], [ações da cena 2], ...]}
Ações: ["clique", x, y], ["mover", x, y], ["clicar"], ["tecla", "F5"], ["esperar", s], ["texto", "abc"].
A tela é 1600x900; o vídeo sai em 1920x1080 com abertura, legenda e a voz do servidor (kokoro). Na fala,
"menos vinte e seis" vira "-26" na legenda."""
import json, os, sys, subprocess, struct, time, textwrap
from PIL import Image, ImageDraw
AQUI = os.path.dirname(os.path.abspath(__file__))
AULA, TRAB = sys.argv[1], sys.argv[2]
VOZ = os.environ.get("VOZ", "pm_alex")
W, H = 1600, 900
M = json.load(open(os.path.join(AQUI, "manual.json")))
num, aula = None, None
for i, m in enumerate(M["modulos"], 1):
    for j, a in enumerate(m["aulas"], 1):
        if a["id"] == AULA: num, aula = f"{i}.{j}", a
A = json.load(open(os.path.join(AQUI, "acoes", AULA + ".json")))
assert len(A["cenas"]) == len(aula["cenas"]), "cenas e ações com tamanhos diferentes"
P = os.path.join(TRAB, AULA); os.makedirs(P, exist_ok=True)
def ff(*a): subprocess.run(["ffmpeg", "-y", "-loglevel", "error", *a], check=True)
def duracao(f): return float(subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", f], capture_output=True, text=True).stdout)

# 1. falas
voz = subprocess.Popen(["python3", "-I", "/opt/mochila/piper/falar.py", "--sempre"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
for k, fala in enumerate(aula["cenas"]):
    voz.stdin.write((json.dumps({"motor": "kokoro", "voz": VOZ, "vel": 1.05, "texto": fala}) + "\n").encode()); voz.stdin.flush()
    n = struct.unpack(">I", voz.stdout.read(4))[0]; open(f"{P}/f{k}.mp3", "wb").write(voz.stdout.read(n))
voz.kill()
dur = [duracao(f"{P}/f{k}.mp3") for k in range(len(aula["cenas"]))]

# 2. gravação
LOG, T0 = [], [0.0]
xd = lambda *a: subprocess.run(["xdotool", *map(str, a)], check=False)
def pos():
    o = subprocess.run(["xdotool", "getmouselocation", "--shell"], capture_output=True, text=True).stdout
    d = dict(l.split("=") for l in o.split()); return int(d["X"]), int(d["Y"])
def mover(x, y, t=0.7):
    x0, y0 = pos(); n = 28
    for k in range(1, n + 1):
        s = k / n; s = s * s * (3 - 2 * s)
        xx, yy = int(x0 + (x - x0) * s), int(y0 + (y - y0) * s)
        xd("mousemove", xx, yy); LOG.append(("m", time.time() - T0[0], xx, yy)); time.sleep(t / n)
def fazer(ac, gravando=True):
    for a in ac:
        if a[0] == "mover": mover(a[1], a[2]) if gravando else xd("mousemove", a[1], a[2])
        elif a[0] == "clique":
            if gravando: mover(a[1], a[2])
            else: xd("mousemove", a[1], a[2]); time.sleep(0.6)
            xd("click", 1); LOG.append(("c", time.time() - T0[0], *pos())); time.sleep(0.4)
        elif a[0] == "clicar": xd("click", 1); LOG.append(("c", time.time() - T0[0], *pos())); time.sleep(0.4)
        elif a[0] == "tecla": xd("key", a[1]); time.sleep(0.3)
        elif a[0] == "texto": xd("type", "--delay", "70", a[1])
        elif a[0] == "esperar": time.sleep(a[1])
        elif a[0] == "arrastar":
            mover(a[1], a[2]) if gravando else xd("mousemove", a[1], a[2])
            xd("mousedown", 1); time.sleep(0.2); mover(a[3], a[4], 1.4) if gravando else xd("mousemove", a[3], a[4])
            time.sleep(0.2); xd("mouseup", 1)
fazer(A.get("antes", []), gravando=False); xd("mousemove", 1580, 885); time.sleep(1.5)
rec = subprocess.Popen(["ffmpeg", "-y", "-loglevel", "error", "-f", "x11grab", "-draw_mouse", "0", "-framerate", "30",
                        "-video_size", f"{W}x{H}", "-i", os.environ.get("DISPLAY", ":77"), "-c:v", "libx264", "-preset", "veryfast",
                        "-crf", "16", "-pix_fmt", "yuv420p", f"{P}/tela.mp4"], stdin=subprocess.PIPE)
T0[0] = time.time(); LOG.append(("m", 0, 1580, 885)); time.sleep(0.8)
inicios = []
for k, ac in enumerate(A["cenas"]):
    ini = time.time() - T0[0]; inicios.append(ini)
    fazer(ac)
    resto = dur[k] + 0.7 - (time.time() - T0[0] - ini)
    if resto > 0: time.sleep(resto)
time.sleep(1.2)
rec.stdin.write(b"q"); rec.stdin.flush(); rec.wait(30)
fazer(A.get("depois", []), gravando=False)

# 3. seta e anel do clique
S = Image.new("RGBA", (40, 54), (0, 0, 0, 0)); d = ImageDraw.Draw(S)
pts = [(2, 2), (2, 45), (13, 35), (20, 51), (27, 48), (20, 33), (34, 33)]
d.polygon(pts, fill=(255, 255, 255, 255)); d.line(pts + [pts[0]], fill=(0, 0, 0, 255), width=2)
mv = [x for x in LOG if x[0] == "m"]; ck = [x for x in LOG if x[0] == "c"]
def onde(tt):
    p = mv[0]
    for m_ in mv:
        if m_[1] <= tt: p = m_
        else: break
    return p[2], p[3]
dec = subprocess.Popen(["ffmpeg", "-loglevel", "error", "-i", f"{P}/tela.mp4", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], stdout=subprocess.PIPE)
enc = subprocess.Popen(["ffmpeg", "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}", "-r", "30", "-i", "-",
                        "-vf", "scale=1920:1080:flags=lanczos", "-c:v", "libx264", "-crf", "17", "-preset", "veryfast", "-pix_fmt", "yuv420p", f"{P}/tela-seta.mp4"], stdin=subprocess.PIPE)
i = 0
while True:
    b = dec.stdout.read(W * H * 3)
    if len(b) < W * H * 3: break
    im = Image.frombytes("RGB", (W, H), b); tt = i / 30; x, y = onde(tt); dr = ImageDraw.Draw(im, "RGBA")
    for c in ck:
        a = tt - c[1]
        if 0 <= a < 0.6:
            r = int(16 + 44 * a / 0.6); al = int(230 * (1 - a / 0.6))
            dr.ellipse([c[2] - r, c[3] - r, c[2] + r, c[3] + r], outline=(240, 122, 16, al), width=6)
    im.paste(S, (x - 2, y - 2), S); enc.stdin.write(im.tobytes()); i += 1
enc.stdin.close(); enc.wait()

# 4. abertura, legenda e falas
INTRO = 3.0
logo = os.path.join(AQUI, "logo.png")
fonte = lambda p: f"/usr/share/fonts/opentype/inter/Inter-{p}.otf"
tit = aula["titulo"].replace(":", "\\:").replace("'", "")
ff("-f", "lavfi", "-i", "color=c=0xF07A10:s=1920x1080:d=3:r=30", "-i", logo, "-filter_complex",
   f"[1]scale=280:-1[l];[0][l]overlay=(W-w)/2:200,drawtext=fontfile={fonte('Bold')}:text='Studio dos Mochileiros - Aula {num}':fontcolor=white:fontsize=46:x=(w-tw)/2:y=580,"
   f"drawtext=fontfile={fonte('ExtraBold')}:text='{tit}':fontcolor=white:fontsize=78:x=(w-tw)/2:y=650,drawbox=y=ih-100:w=iw:h=100:color=black@1:t=fill,"
   f"drawtext=fontfile={fonte('Medium')}:text='Manual - versão {M['versao']}':fontcolor=0xFFB15C:fontsize=34:x=(w-tw)/2:y=h-67,format=yuv420p",
   "-c:v", "libx264", "-crf", "18", "-t", "3", f"{P}/abertura.mp4")
def ts(s): return f"{int(s // 3600)}:{int(s % 3600 // 60):02d}:{s % 60:05.2f}"
ass = ("[Script Info]\nScriptType: v4.00+\nPlayResX: 1920\nPlayResY: 1080\n\n[V4+ Styles]\n"
       "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
       "Style: B,Inter,44,&H00FFFFFF,&H00FFFFFF,&H00000000,&HB4000000,-1,0,0,0,100,100,0,0,3,14,0,2,180,180,54,1\n"
       "Style: T,Inter,44,&H00FFFFFF,&H00FFFFFF,&H00000000,&HB4000000,-1,0,0,0,100,100,0,0,3,14,0,8,180,180,170,1\n\n[Events]\n"
       "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n")
for k, fala in enumerate(aula["cenas"]):
    a = INTRO + inicios[k]; b = a + dur[k] + 0.3
    txt = fala.replace("menos vinte e seis", "-26")
    ys = [x[2] for x in A["cenas"][k] if x[0] in ("mover", "clique")]
    st = "T" if ys and max(ys) > 560 else "B"
    p = textwrap.wrap(txt, 60); blocos = [p[q:q + 2] for q in range(0, len(p), 2)]
    tot = sum(len(" ".join(x)) for x in blocos); ini = a
    for bl in blocos:
        fim = ini + (b - a) * len(" ".join(bl)) / tot
        ass += f"Dialogue: 0,{ts(ini)},{ts(fim)},{st},,0,0,0,," + "\\N".join(bl) + "\n"; ini = fim
open(f"{P}/legenda.ass", "w").write(ass)
ins, fil = [], []
for k in range(len(aula["cenas"])):
    ins += ["-i", f"{P}/f{k}.mp3"]; dl = int((INTRO + inicios[k]) * 1000); fil.append(f"[{k + 2}]adelay={dl}|{dl}[a{k}]")
mix = "".join(f"[a{k}]" for k in range(len(aula["cenas"]))) + f"amix=inputs={len(aula['cenas'])}:normalize=0,apad[aud]"
fc = f"[0][1]concat=n=2:v=1:a=0[v0];[v0]ass={P}/legenda.ass[v];" + ";".join(fil) + ";" + mix
saida = os.path.join(TRAB, f"aula-{num.replace('.', '-')}-{AULA}.mp4")
ff("-i", f"{P}/abertura.mp4", "-i", f"{P}/tela-seta.mp4", *ins, "-filter_complex", fc, "-map", "[v]", "-map", "[aud]", "-shortest",
   "-c:v", "libx264", "-crf", "20", "-c:a", "aac", "-b:a", "128k", "-movflags", "+faststart", saida)
print(saida, round(duracao(saida), 1), "s")
