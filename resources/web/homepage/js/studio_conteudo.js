/* Studio dos Mochileiros: o que a Parametrização do Studio (no portal) manda mostrar na página inicial (28/11/2026):
   aviso no topo, boas-vindas com vídeo, dica do dia, atalhos e Pedir ajuda. Guarda uma cópia para abrir sem internet. */
var STUDIO_CONTEUDO_URL = "https://mochiladenerd.com.br/studio/conteudo.json";

function StudioTexto(tag, classe, texto) {
	var el = document.createElement(tag);
	if (classe) el.className = classe;
	if (texto) el.textContent = texto;
	return el;
}

function StudioAbrirLink(link) {
	if (!link) return;
	if (link === "studio:maker") { AbrirMaker(); return; }
	OpenUrlInLocalBrowser(link);
}

function StudioMontar(c) {
	if (!c) return;
	// aviso no topo
	var av = document.getElementById("StudioAviso");
	av.innerHTML = "";
	if (c.aviso && c.aviso.texto) {
		var faixa = StudioTexto("div", "StudioAvisoFaixa", c.aviso.texto);
		faixa.style.background = c.aviso.cor || "#F07A10";
		if (c.aviso.link) { faixa.style.cursor = "pointer"; faixa.onclick = function () { StudioAbrirLink(c.aviso.link); }; }
		av.appendChild(faixa);
	}
	// boas-vindas
	var bv = document.getElementById("StudioBoasVindas");
	bv.innerHTML = "";
	if (c.boas_vindas && (c.boas_vindas.titulo || c.boas_vindas.texto)) {
		var cx = StudioTexto("div", "StudioCartao", "");
		cx.appendChild(StudioTexto("div", "StudioCartaoTitulo", c.boas_vindas.titulo));
		cx.appendChild(StudioTexto("div", "StudioCartaoTexto", c.boas_vindas.texto));
		if (c.boas_vindas.video) {
			var b = StudioTexto("button", "MakerBtn StudioBtnVideo", "▶ Assistir o vídeo");
			b.onclick = function () { OpenUrlInLocalBrowser(c.boas_vindas.video); };
			cx.appendChild(b);
		}
		bv.appendChild(cx);
	}
	// dica do dia (uma por dia, com "próxima")
	var dc = document.getElementById("StudioDica");
	dc.innerHTML = "";
	var dicas = c.dicas || [];
	if (dicas.length) {
		var i = Math.floor(Date.now() / 86400000) % dicas.length;
		var mostra = function () {
			dc.innerHTML = "";
			var d = dicas[i];
			var cx = StudioTexto("div", "StudioCartao StudioDicaCartao", "");
			cx.appendChild(StudioTexto("div", "StudioRotulo", "Dica do Nerd"));
			if (d.imagem) { var im = document.createElement("img"); im.src = d.imagem; im.alt = ""; im.className = "StudioDicaImg"; cx.appendChild(im); }
			cx.appendChild(StudioTexto("div", "StudioCartaoTitulo", d.titulo));
			cx.appendChild(StudioTexto("div", "StudioCartaoTexto", d.texto));
			var pe = StudioTexto("div", "StudioPe", "");
			if (d.link) { var s = StudioTexto("a", "MakerLink", "Saiba mais"); s.onclick = function () { OpenUrlInLocalBrowser(d.link); }; pe.appendChild(s); }
			if (dicas.length > 1) { var p = StudioTexto("a", "MakerLink", "Próxima dica ›"); p.onclick = function () { i = (i + 1) % dicas.length; mostra(); }; pe.appendChild(p); }
			cx.appendChild(pe);
			dc.appendChild(cx);
		};
		mostra();
	}
	// atalhos da esquerda e Pedir ajuda
	if (c.atalhos && c.atalhos.length) {
		var area = document.getElementById("StudioAtalhos");
		area.innerHTML = "";
		c.atalhos.forEach(function (a) {
			var item = StudioTexto("div", "BtnItem" + (a.link === "studio:maker" ? " BtnMoch" : ""), "");
			if (a.link === "studio:maker") item.setAttribute("menu", "maker");
			item.appendChild(StudioTexto("div", "", a.rotulo));
			item.appendChild(StudioTexto("div", a.link === "studio:maker" ? "NavArrow icon16" : "ShortcutIcon icon16", ""));
			item.onclick = function () { StudioAbrirLink(a.link); };
			area.appendChild(item);
		});
	}
	var aj = document.getElementById("StudioAjuda");
	aj.innerHTML = "";
	if (c.ajuda && c.ajuda.link) {
		var item = StudioTexto("div", "BtnItem StudioBtnAjuda", "");
		item.appendChild(StudioTexto("div", "", "Pedir ajuda a um Nerd"));
		item.appendChild(StudioTexto("div", "ShortcutIcon icon16", ""));
		item.onclick = function () { OpenUrlInLocalBrowser(c.ajuda.link); };
		aj.appendChild(item);
	}
}

function StudioCarregarConteudo() {
	try { var guardado = localStorage.getItem("StudioConteudo"); if (guardado) StudioMontar(JSON.parse(guardado)); } catch (e) {}
	fetch(STUDIO_CONTEUDO_URL, { cache: "no-store" })
		.then(function (r) { if (!r.ok) throw new Error(r.status); return r.json(); })
		.then(function (c) { try { localStorage.setItem("StudioConteudo", JSON.stringify(c)); } catch (e) {} StudioMontar(c); })
		.catch(function () {});
}

window.addEventListener("load", function () { setTimeout(StudioCarregarConteudo, 200); });
