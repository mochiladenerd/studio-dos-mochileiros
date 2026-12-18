/* Studio dos Mochileiros: a vitrine do Mochileiros Maker 3D dentro da página inicial (28/11/2026).
   Lê do portal os arquivos prontos da Mochila de Nerd e abre a peça direto no Studio pelo link
   orcaslicer://open?file=..., o mesmo que o MakerWorld usa: o Studio baixa e põe a peça na mesa.
   Arquivo só de mochileiro ou pago abre a página dele no portal. */
var MAKER_PORTAL = "https://mochiladenerd.com.br";
var m_Maker = { carregado: false, arquivos: [], cat: "", busca: "" };

function AbrirMaker() {
	GotoMenu("maker");
	if (!m_Maker.carregado) CarregarMaker();
}

function CarregarMaker() {
	var aviso = document.getElementById("MakerAviso");
	aviso.textContent = "Carregando os arquivos dos Mochileiros...";
	aviso.style.display = "";
	fetch(MAKER_PORTAL + "/studio/vitrine.json", { cache: "no-store" })
		.then(function (r) { if (!r.ok) throw new Error(r.status); return r.json(); })
		.then(function (d) {
			m_Maker.arquivos = d.arquivos || [];
			m_Maker.carregado = true;
			aviso.style.display = "none";
			MontarCategoriasMaker();
			DesenharMaker();
		})
		.catch(function () {
			aviso.textContent = "Não consegui falar com o portal. Confira a internet e tente de novo.";
			var b = document.createElement("a"); b.className = "MakerLink"; b.textContent = " Tentar de novo";
			b.onclick = CarregarMaker; aviso.appendChild(b);
		});
}

function MontarCategoriasMaker() {
	var caixa = document.getElementById("MakerCats");
	caixa.innerHTML = "";
	var cats = [];
	m_Maker.arquivos.forEach(function (a) { if (a.categoria && cats.indexOf(a.categoria) < 0) cats.push(a.categoria); });
	cats.sort(function (x, y) { return x.localeCompare(y, "pt-BR"); });
	[""].concat(cats).forEach(function (c) {
		var b = document.createElement("button");
		b.className = "MakerChip" + (c === m_Maker.cat ? " on" : "");
		b.textContent = c || "Todos";
		b.onclick = function () { m_Maker.cat = c; MontarCategoriasMaker(); DesenharMaker(); };
		caixa.appendChild(b);
	});
}

function SemAcento(t) { return (t || "").normalize("NFD").replace(/[̀-ͯ]/g, "").toLowerCase(); }

function DesenharMaker() {
	var grade = document.getElementById("MakerGrade");
	grade.innerHTML = "";
	var busca = SemAcento(m_Maker.busca);
	var lista = m_Maker.arquivos.filter(function (a) {
		if (m_Maker.cat && a.categoria !== m_Maker.cat) return false;
		return !busca || SemAcento(a.titulo + " " + a.resumo + " " + a.categoria).indexOf(busca) >= 0;
	});
	document.getElementById("MakerConta").textContent = lista.length + (lista.length === 1 ? " arquivo" : " arquivos");
	if (!lista.length) {
		var v = document.createElement("div"); v.className = "MakerVazio";
		v.textContent = "Nenhum arquivo com essa busca."; grade.appendChild(v); return;
	}
	lista.forEach(function (a) {
		var c = document.createElement("div"); c.className = "MakerCard";
		var foto = document.createElement("div"); foto.className = "MakerFoto";
		if (a.capa) { var img = document.createElement("img"); img.loading = "lazy"; img.src = a.capa; img.alt = ""; foto.appendChild(img); }
		if (a.formato) { var f = document.createElement("span"); f.className = "MakerFormato"; f.textContent = a.formato.toUpperCase(); foto.appendChild(f); }
		if (a.personalizado) { var pz = document.createElement("span"); pz.className = "MakerPers"; pz.textContent = "PERSONALIZADO"; foto.appendChild(pz); }
		c.appendChild(foto);
		var t = document.createElement("div"); t.className = "MakerTitulo"; t.textContent = a.titulo; t.title = a.titulo; c.appendChild(t);
		var s = document.createElement("div"); s.className = "MakerSub";
		s.textContent = (a.categoria ? a.categoria + " · " : "") + a.downloads + (a.downloads === 1 ? " download" : " downloads");
		c.appendChild(s);
		var b = document.createElement("button");
		// 1.12.09: STL/3MF comum baixa na hora e abre no Studio; o personalizado abre a página dele no portal
		if (a.abrir) {
			b.className = "MakerBtn"; b.textContent = "Baixar e abrir";
			b.onclick = function () {
				OpenUrlInLocalBrowser("orcaslicer://open?file=" + encodeURIComponent(a.abrir));
				b.textContent = "Baixando..."; setTimeout(function () { b.textContent = "Baixar e abrir"; }, 4000);
			};
		} else {
			b.className = "MakerBtn MakerBtn2";
			b.textContent = a.personalizado ? "Personalizar no portal" : (a.preco_cents ? "Ver no portal (pago)" : "Ver no portal (mochileiros)");
			b.onclick = function () { OpenUrlInLocalBrowser(a.pagina); };
		}
		c.appendChild(b);
		var l = document.createElement("a"); l.className = "MakerLink"; l.textContent = "Detalhes no portal";
		l.onclick = function () { OpenUrlInLocalBrowser(a.pagina); };
		c.appendChild(l);
		grade.appendChild(c);
	});
}

function BuscarMaker(v) { m_Maker.busca = v; DesenharMaker(); }
