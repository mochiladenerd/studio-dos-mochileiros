"""Gera os PDFs do manual a partir do manual.json: o completo (separado por módulo), um por módulo e um por aula.

Uso: python3 gerar_pdf.py <pasta das fotos> <pasta de saída>. O texto de cada aula é o mesmo roteiro dos vídeos,
então o PDF da aula entra no EAD como material da aula e conta a mesma coisa que o vídeo."""
import json, os, sys, html, subprocess, base64, tempfile
AQUI = os.path.dirname(os.path.abspath(__file__))
FOTOS, SAIDA = sys.argv[1], sys.argv[2]
os.makedirs(SAIDA, exist_ok=True)
M = json.load(open(os.path.join(AQUI, "manual.json")))
LOGO = os.path.join(AQUI, "logo.png")
e = lambda s: html.escape(str(s))

def img(nome):
    p = os.path.join(FOTOS, nome)
    if not os.path.exists(p): return ""
    return "data:image/png;base64," + base64.b64encode(open(p, "rb").read()).decode()

CSS = """
@page{size:A4;margin:16mm 15mm 18mm}
body{font-family:Inter,'Noto Sans',sans-serif;color:#1d2330;font-size:10.5pt;line-height:1.5;margin:0}
.capa{page-break-after:always;height:263mm;background:#F07A10;color:#fff;display:flex;flex-direction:column;align-items:center;justify-content:center;margin:-16mm -15mm 0;position:relative;text-align:center}
.capa img{width:150px}.capa h1{font-size:34pt;margin:18px 0 4px;font-weight:800}.capa h2{font-size:17pt;font-weight:600;margin:0}
.capa .faixa{position:absolute;left:0;right:0;bottom:0;height:22mm;background:#000;color:#FFB15C;display:flex;align-items:center;justify-content:center;font-size:12pt}
h3.tit{font-size:20pt;color:#F07A10;margin:0 0 10px}
.sumario .mod{font-weight:700;margin-top:8px}.sumario .aula{margin:0 0 0 16px;color:#445;line-height:1.35}
.modulo{page-break-before:always;border-left:8px solid #F07A10;padding:6px 0 6px 14px;margin-bottom:16px}
.modulo .n{font-size:10pt;color:#F07A10;font-weight:700;letter-spacing:.5px}.modulo h2{font-size:24pt;margin:2px 0}.modulo p{color:#556;margin:0}
.aula{page-break-inside:auto;margin-bottom:22px}.aula h4{font-size:15pt;margin:14px 0 2px}.aula .obj{color:#556;font-style:italic;margin-bottom:8px}
.aula ol{margin:6px 0 8px 18px;padding:0}.aula li{margin:2px 0}
.foto{margin:8px 0;text-align:center}.foto img{max-width:100%;border:1px solid #d5d8dd;border-radius:6px}
.falta{border:1.5px dashed #F07A10;border-radius:6px;padding:8px;color:#c25e00;font-size:9pt;margin:6px 0}
.dica{background:#fff3e6;border-radius:6px;padding:7px 10px;margin:6px 0;font-size:9.5pt}.dica b{color:#c25e00}
.video{font-size:9pt;color:#667;border-top:1px solid #eef0f2;padding-top:6px;margin-top:8px}
.uma .capa-aula{border-left:8px solid #F07A10;padding:4px 0 4px 14px;margin-bottom:10px}.uma .capa-aula .n{color:#F07A10;font-weight:700;font-size:10pt}
"""

def aula_html(a, num):
    h = f'<div class="aula"><h4>{num} {e(a["titulo"])}</h4><div class="obj">{e(a["objetivo"])}</div><b>Passo a passo</b><ol>'
    h += "".join(f"<li>{e(p)}</li>" for p in a["passos"]) + "</ol>"
    for f in a.get("fotos", []):
        s = img(f)
        if s: h += f'<div class="foto"><img src="{s}"></div>'
    for f in a.get("fotos_a_tirar", []):
        h += f'<div class="falta">Foto a tirar: {e(f)}</div>'
    for d in a.get("dicas", []):
        h += f'<div class="dica"><b>Dica:</b> {e(d)}</div>'
    h += f'<div class="video">No curso do EAD esta aula tem vídeo com o mesmo conteúdo.</div></div>'
    return h

def capa(sub):
    lg = "data:image/png;base64," + base64.b64encode(open(LOGO, "rb").read()).decode()
    return (f'<div class="capa"><img src="{lg}"><h1>{e(M["titulo"])}</h1><h2>{e(sub)}</h2>'
            f'<div class="faixa">Manual - versão {e(M["versao"])}</div></div>')

def pdf(nome, corpo):
    doc = f'<!doctype html><html lang="pt-BR"><head><meta charset="utf-8"><style>{CSS}</style></head><body>{corpo}</body></html>'
    with tempfile.NamedTemporaryFile("w", suffix=".html", delete=False, dir=SAIDA) as t:
        t.write(doc); origem = t.name
    destino = os.path.join(SAIDA, nome)
    subprocess.run(["chromium", "--headless", "--no-sandbox", "--disable-gpu", "--no-pdf-header-footer",
                    f"--print-to-pdf={destino}", "file://" + origem], check=True, capture_output=True, timeout=180)
    os.remove(origem)
    return destino

# completo
som = '<div class="sumario"><h3 class="tit" style="margin-top:18px">Sumário</h3>'
corpo = ""
for i, m in enumerate(M["modulos"], 1):
    som += f'<div class="mod">Módulo {i} - {e(m["titulo"])}</div>'
    corpo += f'<div class="modulo"><div class="n">MÓDULO {i}</div><h2>{e(m["titulo"])}</h2><p>{e(m["resumo"])}</p></div>'
    for j, a in enumerate(m["aulas"], 1):
        som += f'<div class="aula">{i}.{j} {e(a["titulo"])}</div>'
        corpo += aula_html(a, f"{i}.{j}")
som += "</div>"
apres = f'<div><h3 class="tit">Como usar este manual</h3><p>{e(M["apresentacao"])}</p></div>'
feitos = [pdf("manual-completo.pdf", capa(M["subtitulo"]) + '<div style="page-break-after:always">' + apres + som + '</div>' + corpo)]
# por módulo e por aula
for i, m in enumerate(M["modulos"], 1):
    c = "".join(aula_html(a, f"{i}.{j}") for j, a in enumerate(m["aulas"], 1))
    feitos.append(pdf(f"modulo-{i}-{m['id']}.pdf", capa(f"Módulo {i} - {m['titulo']}") +
                      f'<div class="modulo" style="page-break-before:auto"><div class="n">MÓDULO {i}</div><h2>{e(m["titulo"])}</h2><p>{e(m["resumo"])}</p></div>' + c))
    for j, a in enumerate(m["aulas"], 1):
        cab = f'<div class="uma"><div class="capa-aula"><div class="n">{e(M["titulo"])} - Módulo {i} - {e(m["titulo"])}</div></div></div>'
        feitos.append(pdf(f"aula-{i}-{j}-{a['id']}.pdf", cab + aula_html(a, f"Aula {i}.{j} -")))
print(len(feitos), "PDFs em", SAIDA)
