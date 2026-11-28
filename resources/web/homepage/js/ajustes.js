/* Studio dos Mochileiros: os Ajustes do Nerd na página inicial (28/11/2026). A lista vem do portal pelo programa
   (com o passe do login); o programa busca os valores só ao ativar e aplica por cima do perfil ao fatiar. */
var m_Ajustes = { lista: [], ativo: 0, nomeAtivo: "" };

function AbrirAjustes() {
	GotoMenu("ajustes");
	document.getElementById("AjustesAviso").textContent = "Buscando os Ajustes do Nerd...";
	SendWXMessage(JSON.stringify({ command: "studio_ajustes_listar" }));
}

function AjustesTexto(tag, classe, texto) {
	var el = document.createElement(tag);
	if (classe) el.className = classe;
	if (texto) el.textContent = texto;
	return el;
}

function DesenharAjustes() {
	var grade = document.getElementById("AjustesGrade");
	grade.innerHTML = "";
	var estado = document.getElementById("AjustesEstado");
	estado.innerHTML = "";
	if (m_Ajustes.ativo) {
		estado.appendChild(AjustesTexto("span", "", "Ativo: " + (m_Ajustes.nomeAtivo || "")));
		var d = AjustesTexto("button", "MakerBtn MakerBtn2", "Desligar");
		d.onclick = function () { SendWXMessage(JSON.stringify({ command: "studio_ajuste_desligar" })); };
		estado.appendChild(d);
	} else {
		estado.appendChild(AjustesTexto("span", "", "Nenhum ajuste ativo: vale o perfil da marca."));
	}
	m_Ajustes.lista.forEach(function (a) {
		var c = AjustesTexto("div", "MakerCard AjusteCard" + (a.id === m_Ajustes.ativo ? " ativo" : ""), "");
		var t = AjustesTexto("div", "MakerTitulo", a.nome); t.title = a.nome; c.appendChild(t);
		var selos = AjustesTexto("div", "AjusteSelos", "");
		if (a.testado) selos.appendChild(AjustesTexto("span", "AjusteSelo ok", "✓ Testado"));
		if (a.rascunho) selos.appendChild(AjustesTexto("span", "AjusteSelo", "Rascunho (só a equipe)"));
		selos.appendChild(AjustesTexto("span", "AjusteSelo", "v" + a.versao));
		c.appendChild(selos);
		c.appendChild(AjustesTexto("div", "MakerSub AjusteDesc", a.descricao || ""));
		if (a.vale_para) c.appendChild(AjustesTexto("div", "MakerSub", "Vale para: " + a.vale_para));
		if (a.muda) c.appendChild(AjustesTexto("div", "MakerSub", "Muda: " + a.muda));
		var b = AjustesTexto("button", "MakerBtn", a.id === m_Ajustes.ativo ? "Em uso" : "Usar nas próximas fatiadas");
		b.disabled = a.id === m_Ajustes.ativo;
		b.onclick = function () {
			b.textContent = "Ativando...";
			SendWXMessage(JSON.stringify({ command: "studio_ajuste_ativar", id: a.id }));
		};
		c.appendChild(b);
		grade.appendChild(c);
	});
}

function StudioRecebe(p) {
	var aviso = document.getElementById("AjustesAviso");
	if (p.command === "studio_ajustes") {
		if (!p.entrou) {
			aviso.textContent = p.erro || "Entre com a sua conta dos Mochileiros (no alto, à esquerda) para usar os Ajustes do Nerd.";
			m_Ajustes.lista = []; DesenharAjustes(); return;
		}
		if (p.erro) { aviso.textContent = p.erro; return; }
		m_Ajustes.lista = p.data || [];
		m_Ajustes.ativo = p.ativo || 0;
		aviso.textContent = m_Ajustes.lista.length ? "" : "Ainda não há Ajustes do Nerd liberados.";
		DesenharAjustes();
	} else if (p.command === "studio_ajuste_estado") {
		m_Ajustes.ativo = p.id || 0;
		m_Ajustes.nomeAtivo = p.nome || "";
		if (p.erro) aviso.textContent = p.erro;
		DesenharAjustes();
	}
}

(function () {
	var original = window.postMessage;
	window.postMessage = function (p) {
		if (p && typeof p === "object" && typeof p.command === "string" && p.command.indexOf("studio_") === 0) {
			StudioRecebe(p);
			return;
		}
		return original.apply(window, arguments);
	};
})();
