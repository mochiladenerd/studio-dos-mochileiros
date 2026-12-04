/* Studio dos Mochileiros: os Ajustes do Nerd na página inicial (28/11/2026). A lista vem do portal pelo programa
   (com o passe do login); o programa busca os valores só ao ativar e aplica por cima do perfil ao fatiar. */
var m_Ajustes = { lista: [], ativo: 0, nomeAtivo: "", versao: 0, equipe: false, ligados: [] };
// 1.12.01: vários ligados ao mesmo tempo (só os que combinam com outros). "ligados" vem em ordem de prioridade.
function AjusteLigado(id) { return m_Ajustes.ligados.some(function (l) { return l.id === id; }); }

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
	if (m_Ajustes.ligados.length) {
		estado.className = "AjustesEstado ligado";
		var txt = AjustesTexto("div", "AjustesEstadoTexto", "");
		var nomes = m_Ajustes.ligados.map(function (l) { return l.nome + (l.versao ? " (v" + l.versao + ")" : ""); }).join(", ");
		txt.appendChild(AjustesTexto("b", "", (m_Ajustes.ligados.length > 1 ? "★ Ajustes do Nerd ligados: " : "★ Ajuste do Nerd ativo: ") + nomes));
		txt.appendChild(AjustesTexto("span", "", m_Ajustes.equipe
			? "Equipe: os valores estão nos campos do processo. Mude o que quiser, teste e mande uma versão nova para o portal (aba Ajuste do Nerd do processo)."
			: "Entra em toda fatiada. Os campos que ele muda ficam travados no processo; o quadro completo fica na aba Ajuste do Nerd."));
		estado.appendChild(txt);
		if (m_Ajustes.equipe) {
			var env = AjustesTexto("button", "MakerBtn", "Mandar para o portal");
			env.onclick = function () {
				env.textContent = "Mandando...";
				env.disabled = true;
				SendWXMessage(JSON.stringify({ command: "studio_ajuste_enviar" }));
			};
			estado.appendChild(env);
		}
		var d = AjustesTexto("button", "MakerBtn MakerBtn2", m_Ajustes.ligados.length > 1 ? "Desligar todos" : "Desligar");
		d.onclick = function () { SendWXMessage(JSON.stringify({ command: "studio_ajuste_desligar" })); };
		estado.appendChild(d);
	} else {
		estado.className = "AjustesEstado";
		estado.appendChild(AjustesTexto("span", "", "Nenhum ajuste ativo: vale o perfil da marca."));
	}
	m_Ajustes.lista.forEach(function (a) {
		var ligado = AjusteLigado(a.id);
		var c = AjustesTexto("div", "MakerCard AjusteCard" + (ligado ? " ativo" : ""), "");
		var t = AjustesTexto("div", "MakerTitulo", a.nome); t.title = a.nome; c.appendChild(t);
		var selos = AjustesTexto("div", "AjusteSelos", "");
		if (a.testado) selos.appendChild(AjustesTexto("span", "AjusteSelo ok", "✓ Testado"));
		if (a.rascunho) selos.appendChild(AjustesTexto("span", "AjusteSelo", "Rascunho (só a equipe)"));
		if (a.combina) selos.appendChild(AjustesTexto("span", "AjusteSelo ok", "Combina com outros"));
		if (a.prioridade) selos.appendChild(AjustesTexto("span", "AjusteSelo", "Prioridade " + a.prioridade));
		selos.appendChild(AjustesTexto("span", "AjusteSelo", "v" + a.versao));
		c.appendChild(selos);
		c.appendChild(AjustesTexto("div", "MakerSub AjusteDesc", a.descricao || ""));
		if (a.vale_para) c.appendChild(AjustesTexto("div", "MakerSub", "Vale para: " + a.vale_para));
		if (a.muda) c.appendChild(AjustesTexto("div", "MakerSub", "Muda: " + a.muda));
		var b = AjustesTexto("button", "MakerBtn" + (ligado ? " MakerBtn2" : ""), ligado ? "Desligar este" : "Usar nas próximas fatiadas");
		b.onclick = function () {
			b.textContent = ligado ? "Desligando..." : "Ativando...";
			SendWXMessage(JSON.stringify(ligado ? { command: "studio_ajuste_desligar", id: a.id } : { command: "studio_ajuste_ativar", id: a.id }));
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
		if (p.ativos) m_Ajustes.ligados = m_Ajustes.ligados.filter(function (l) { return p.ativos.indexOf(l.id) >= 0; });
		aviso.textContent = m_Ajustes.lista.length ? "" : "Ainda não há Ajustes do Nerd liberados.";
		DesenharAjustes();
	} else if (p.command === "studio_ajuste_estado") {
		m_Ajustes.ativo = p.id || 0;
		m_Ajustes.nomeAtivo = p.nome || "";
		m_Ajustes.versao = p.versao || 0;
		m_Ajustes.equipe = !!p.equipe;
		m_Ajustes.ligados = p.ligados || (p.id ? [{ id: p.id, nome: p.nome, versao: p.versao }] : []);
		if (p.erro) aviso.textContent = p.erro;
		DesenharAjustes();
		AjustesSelo();
	} else if (p.command === "studio_ajuste_enviado") {
		aviso.textContent = p.ok ? "Versão " + p.versao + " gravada no portal. Ela fica em rascunho até alguém liberar no portal."
			: (p.erro || "Não deu para mandar agora.");
		DesenharAjustes();
	}
}

// Selo no item "Ajustes do Nerd" do menu da página inicial: aparece em qualquer tela enquanto houver ajuste ativo.
function AjustesSelo() {
	var item = document.querySelector('[menu="ajustes"]');
	if (!item) return;
	var selo = item.querySelector(".AjusteSeloMenu");
	var tem = m_Ajustes.ligados.length > 0;
	if (tem && !selo) {
		selo = AjustesTexto("span", "AjusteSeloMenu", "ativo");
		item.appendChild(selo);
	} else if (!tem && selo) {
		selo.remove();
	}
	if (selo) {
		selo.textContent = m_Ajustes.ligados.length > 1 ? m_Ajustes.ligados.length + " ligados" : "ativo";
		selo.title = m_Ajustes.ligados.map(function (l) { return l.nome; }).join(", ");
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

// Ao abrir a página inicial, pergunta ao programa se já há um ajuste ativo (para o selo do menu).
window.addEventListener("load", function () {
	try { SendWXMessage(JSON.stringify({ command: "studio_ajuste_estado" })); } catch (e) {}
});
