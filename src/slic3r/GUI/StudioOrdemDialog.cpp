#include "StudioTema.hpp"
#include "StudioEscolha.hpp"
#include "StudioOrdemDialog.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <memory>

#include <wx/checkbox.h>
#include <wx/checklst.h>
#include <wx/choice.h>
#include <wx/filename.h>
#include <wx/msgdlg.h>
#include <wx/panel.h>
#include <wx/progdlg.h>
#include <wx/radiobut.h>
#include <wx/scrolwin.h>
#include <wx/simplebook.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/stdpaths.h>
#include <wx/textctrl.h>
#include <wx/utils.h>
#include <wx/weakref.h>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "Plater.hpp"
#include "PartPlate.hpp"
#include "Jobs/PrintJob.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/Label.hpp"
#include "libslic3r/AppConfig.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r_version.h"
#include "slic3r/Utils/Http.hpp"
#include "StudioMochilaPanel.hpp"
#include "slic3r/Utils/NetworkAgent.hpp"
#include "slic3r/Utils/ICloudServiceAgent.hpp"

namespace Slic3r { namespace GUI {

using json = nlohmann::json;

namespace {

wxString tx(const std::string& s) { return wxString::FromUTF8(s.c_str()); }

std::string texto_de(const json& j, const char* k)
{
    if (!j.is_object() || !j.contains(k)) return {};
    const json& v = j[k];
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number_integer()) return std::to_string(v.get<long long>());
    return {};
}

std::shared_ptr<ICloudServiceAgent> nuvem_da_ordem()
{
    NetworkAgent* agent = wxGetApp().getAgent();
    return agent ? agent->get_cloud_agent() : nullptr;
}

const wxColour LARANJA(240, 122, 16);

// O título de cada passo: "1  A ORDEM", em laranja, como na Nova ordem do portal.
wxStaticText* passo(wxWindow* pai, const char* numero, const char* nome)
{
    auto* t = new wxStaticText(pai, wxID_ANY, tx(std::string(numero) + "  " + nome));
    t->SetFont(Label::Head_14);
    t->SetForegroundColour(LARANJA);
    return t;
}

wxStaticText* rotulo(wxWindow* pai, const char* texto)
{
    auto* t = new wxStaticText(pai, wxID_ANY, tx(texto));
    t->SetForegroundColour(wxColour(110, 110, 110));
    return t;
}

// 1.12.5 -> {1, 12, 5}; o que não for número vale 0.
std::vector<int> partes_da_versao(const std::string& v)
{
    std::vector<int> p;
    std::string atual;
    for (char c : v + ".") {
        if (c == '.') { p.push_back(atual.empty() ? 0 : std::atoi(atual.c_str())); atual.clear(); }
        else if (c >= '0' && c <= '9') atual += c;
    }
    while (p.size() < 3) p.push_back(0);
    return p;
}

} // namespace

// "1.12.5" na tela é "1.12.05" (a regra ANO.MM.VV da Mochila de Nerd).
std::string GUI_App::studio_versao_na_tela()
{
    const std::vector<int> p = partes_da_versao(STUDIO_VERSION);
    char buf[32];
    snprintf(buf, sizeof(buf), "%d.%02d.%02d", p[0], p[1], p[2]);
    return buf;
}

void StudioOrdemDialog::abrir(Plater* plater, Modo modo, bool todas)
{
    if (!plater)
        return;
    StudioOrdemDialog dlg(plater, modo, todas);
    dlg.ShowModal();
}

std::vector<int> StudioOrdemDialog::placas_com_peca(Plater* plater)
{
    std::vector<int> v;
    if (!plater) return v;
    PartPlateList& lista = plater->get_partplate_list();
    for (int i = 0; i < lista.get_plate_count(); ++i) {
        PartPlate* pl = lista.get_plate(i);
        if (pl && !pl->empty()) v.push_back(i);
    }
    return v;
}

bool StudioOrdemDialog::todas_fatiadas(Plater* plater)
{
    const auto v = placas_com_peca(plater);
    if (v.empty()) return false;
    for (int i : v) {
        PartPlate* pl = plater->get_partplate_list().get_plate(i);
        if (!pl || !pl->is_slice_result_ready_for_print()) return false;
    }
    return true;
}

StudioOrdemDialog::StudioOrdemDialog(Plater* plater, Modo modo_inicial, bool todas)
    : DPIDialog(static_cast<wxWindow*>(wxGetApp().mainframe), wxID_ANY, tx("Mochila de Nerd"), wxDefaultPosition,
                wxDefaultSize, wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    , m_plater(plater)
{
    SetFont(wxGetApp().normal_font());
    SetBackgroundColour(*wxWHITE);
    m_placa        = m_plater->get_partplate_list().get_curr_plate_index() + 1;
    m_nome_projeto = into_u8(m_plater->get_project_name());
    ler_cores_da_placa();

    const int borda = FromDIP(14);
    auto* topo = new wxBoxSizer(wxVERTICAL);

    // Padrão de modal do portal: título, linha, conteúdo, linha e os botões à esquerda com o principal primeiro.
    m_titulo = new wxStaticText(this, wxID_ANY, tx("Mochila de Nerd - Nova ordem de serviço"));
    m_titulo->SetFont(Label::Head_16);
    topo->Add(m_titulo, 0, wxLEFT | wxRIGHT | wxTOP, borda);
    m_placas_idx = placas_com_peca(m_plater);
    std::string resumo = todas ? std::to_string(m_placas_idx.size()) + " placas" : "Placa " + std::to_string(m_placa);
    if (!m_nome_projeto.empty()) resumo += " - " + m_nome_projeto;
    topo->Add(rotulo(this, resumo.c_str()), 0, wxLEFT | wxRIGHT | wxTOP, borda / 3);
    topo->Add(new wxStaticLine(this), 0, wxEXPAND | wxALL, borda / 2);

    auto* meio = new wxBoxSizer(wxHORIZONTAL);
    auto* esquerda = new wxBoxSizer(wxVERTICAL);
    esquerda->Add(rotulo(this, "COMO MANDAR"), 0, wxBOTTOM, FromDIP(6));
    m_r_agora  = new wxRadioButton(this, wxID_ANY, tx("Imprimir agora"), wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
    m_r_nova   = new wxRadioButton(this, wxID_ANY, tx("Nova ordem de serviço"));
    m_r_juntar = new wxRadioButton(this, wxID_ANY, tx("Juntar a uma ordem aberta"));
    const char* subs[] = {"Uma impressora, no topo da fila", "Entra na Fila da Farm", "Põe esta placa numa OP aberta"};
    wxRadioButton* rs[] = {m_r_agora, m_r_nova, m_r_juntar};
    for (int i = 0; i < 3; ++i) {
        rs[i]->SetFont(Label::Head_14);
        rs[i]->Bind(wxEVT_RADIOBUTTON, [this](wxCommandEvent&) { atualizar(); });
        esquerda->Add(rs[i], 0, wxTOP, FromDIP(8));
        esquerda->Add(rotulo(this, subs[i]), 0, wxLEFT, FromDIP(22));
    }
    esquerda->AddStretchSpacer();
    esquerda->Add(rotulo(this, "Os mesmos campos da Nova\nordem de serviço do portal."), 0, wxTOP, FromDIP(10));
    meio->Add(esquerda, 0, wxEXPAND | wxRIGHT, borda);
    meio->Add(new wxStaticLine(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLI_VERTICAL), 0, wxEXPAND | wxRIGHT, borda);

    m_paginas = new wxSimplebook(this, wxID_ANY);
    m_paginas->SetBackgroundColour(*wxWHITE);
    montar_agora(m_paginas);
    montar_nova(m_paginas);
    montar_juntar(m_paginas);
    meio->Add(m_paginas, 1, wxEXPAND);
    topo->Add(meio, 1, wxEXPAND | wxLEFT | wxRIGHT, borda);

    m_aviso = new wxStaticText(this, wxID_ANY, tx("Buscando as opções no portal..."));
    m_aviso->SetForegroundColour(wxColour(180, 86, 15));
    topo->Add(m_aviso, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, borda);
    topo->Add(new wxStaticLine(this), 0, wxEXPAND | wxALL, borda / 2);

    auto* botoes = new wxBoxSizer(wxHORIZONTAL);
    m_enviar = new Button(this, tx("Pôr na fila"));
    m_enviar->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
    m_enviar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { enviar(); });
    m_cancelar = new Button(this, _L("Cancel"));
    m_cancelar->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
    m_cancelar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
    botoes->Add(m_enviar, 0, wxRIGHT, FromDIP(8));
    botoes->Add(m_cancelar, 0);
    topo->Add(botoes, 0, wxLEFT | wxRIGHT | wxBOTTOM, borda);

    for (size_t k = 0; k < m_placas_idx.size(); ++k) {
        if (todas || m_placas_idx[k] == m_placa - 1) {
            m_placa_chk[k]->SetValue(true);
            m_placa_qtd[k]->Enable(true);
        }
    }
    (modo_inicial == Agora ? m_r_agora : modo_inicial == Juntar ? m_r_juntar : m_r_nova)->SetValue(true);
    SetSizer(topo);
    atualizar();
    SetMinSize(wxSize(FromDIP(940), FromDIP(640)));
    Layout();
    Fit();
    CentreOnParent();
    wxGetApp().UpdateDlgDarkUI(this); studio_tema_vivo(this);

    wxWeakRef<StudioOrdemDialog> eu(this);
    wxGetApp().studio_opcoes_da_ordem([eu](bool ok, std::string corpo) {
        if (!eu) return;
        if (!ok) {
            eu->m_chegou = true;
            eu->m_pode   = false;
            eu->m_erro_opcoes = corpo;
            eu->atualizar();
            return;
        }
        eu->encher(corpo);
    });
}

void StudioOrdemDialog::on_dpi_changed(const wxRect&)
{
    Layout();
    Refresh();
}

StudioOrdemDialog::Modo StudioOrdemDialog::modo() const
{
    return m_r_agora->GetValue() ? Agora : m_r_juntar->GetValue() ? Juntar : Nova;
}

// As cores que a placa usa: o tipo e a cor de cada filamento, na chave que a Fila usa ("PLA#FF0000").
void StudioOrdemDialog::ler_cores_da_placa()
{
    m_cores.clear();
    PresetBundle* pb = wxGetApp().preset_bundle;
    if (!pb)
        return;
    const DynamicPrintConfig cfg = pb->full_config();
    const auto* cores = cfg.option<ConfigOptionStrings>("filament_colour");
    const auto* tipos = cfg.option<ConfigOptionStrings>("filament_type");
    std::vector<int> exts;
    for (int idx : placas_com_peca(m_plater)) {
        PartPlate* pl = m_plater->get_partplate_list().get_plate(idx);
        if (!pl) continue;
        for (int e : pl->get_extruders(true)) {
            if (std::find(exts.begin(), exts.end(), e) == exts.end()) exts.push_back(e);
        }
    }
    std::sort(exts.begin(), exts.end());
    for (int ext : exts) {
        const size_t i = ext > 0 ? size_t(ext - 1) : 0;
        std::string hexa = cores && i < cores->values.size() ? cores->values[i] : "";
        std::string tipo = tipos && i < tipos->values.size() ? tipos->values[i] : "";
        std::string limpo;
        for (char c : hexa)
            if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f'))
                limpo += (char) std::toupper((unsigned char) c);
        limpo = limpo.substr(0, 6);
        std::string t;
        for (char c : tipo) t += (char) std::toupper((unsigned char) c);
        t = t.substr(0, 12);
        Cor cor;
        cor.chave  = t + "#" + limpo;
        cor.tipo_arquivo = t;
        cor.rotulo = "Cor " + std::to_string(ext) + " - " + (t.empty() ? std::string("filamento") : t) + " #" + limpo;
        if (std::none_of(m_cores.begin(), m_cores.end(), [&](const Cor& x) { return x.chave == cor.chave; }))
            m_cores.push_back(cor);
    }
}

void StudioOrdemDialog::montar_agora(wxWindow* pai)
{
    auto* p = new wxPanel(pai);
    p->SetBackgroundColour(*wxWHITE);
    auto* s = new wxBoxSizer(wxVERTICAL);
    s->Add(rotulo(p, "Vira uma ordem avulsa com o nome do arquivo e entra no topo da fila.\nNão interrompe o que já está imprimindo."), 0, wxBOTTOM, FromDIP(12));
    s->Add(passo(p, "", "IMPRESSORA"), 0, wxBOTTOM, FromDIP(6));
    m_ag_qualquer = new wxRadioButton(p, wxID_ANY, tx("Qualquer livre com a cor (a primeira do modelo que ficar pronta)"),
                                      wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
    m_ag_esta = new wxRadioButton(p, wxID_ANY, tx("Esta impressora:"));
    m_ag_imp  = new StudioEscolha(p, wxID_ANY);
    m_ag_qualquer->SetValue(true);
    m_ag_qualquer->Bind(wxEVT_RADIOBUTTON, [this](wxCommandEvent&) { atualizar(); });
    m_ag_esta->Bind(wxEVT_RADIOBUTTON, [this](wxCommandEvent&) { atualizar(); });
    m_ag_imp->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { m_ag_esta->SetValue(true); atualizar(); });
    s->Add(m_ag_qualquer, 0, wxBOTTOM, FromDIP(6));
    auto* linha = new wxBoxSizer(wxHORIZONTAL);
    linha->Add(m_ag_esta, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    linha->Add(m_ag_imp, 1, wxALIGN_CENTER_VERTICAL);
    s->Add(linha, 0, wxEXPAND | wxBOTTOM, FromDIP(12));
    s->Add(rotulo(p, "Cópias"), 0);
    m_ag_copias = new wxSpinCtrl(p, wxID_ANY, "1", wxDefaultPosition, wxSize(FromDIP(90), -1), wxSP_ARROW_KEYS, 1, 200, 1);
    s->Add(m_ag_copias, 0, wxTOP, FromDIP(3));
    p->SetSizer(s);
    m_paginas->AddPage(p, "agora");
}

void StudioOrdemDialog::montar_nova(wxWindow* pai)
{
    m_nova = new wxScrolledWindow(pai, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
    m_nova->SetBackgroundColour(*wxWHITE);
    m_nova->SetScrollRate(0, FromDIP(10));
    wxWindow* p = m_nova;
    auto* colunas = new wxBoxSizer(wxHORIZONTAL);
    auto* c1 = new wxBoxSizer(wxVERTICAL);
    auto* c2 = new wxBoxSizer(wxVERTICAL);
    const int esp = FromDIP(4);

    // 1 A ordem
    c1->Add(passo(p, "1", "A ORDEM"), 0, wxBOTTOM, FromDIP(6));
    c1->Add(rotulo(p, "Nome da ordem"), 0);
    m_nome = new wxTextCtrl(p, wxID_ANY, tx(m_nome_projeto));
    c1->Add(m_nome, 0, wxEXPAND | wxTOP | wxBOTTOM, esp);
    c1->Add(rotulo(p, "De onde vem esta ordem"), 0);
    m_origem = new StudioEscolha(p, wxID_ANY);
    m_origem->Append(tx("Manual - abre uma ordem com o nome que você der"));
    m_origem->Append(tx("Cliente - abre um pedido de serviço para ele"));
    m_origem->Append(tx("Pedido - um pedido de serviço em aberto"));
    m_origem->SetSelection(0);
    m_origem->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { atualizar(); });
    c1->Add(m_origem, 0, wxEXPAND | wxTOP | wxBOTTOM, esp);
    m_linha_cliente = new wxBoxSizer(wxHORIZONTAL);
    m_busca = new wxTextCtrl(p, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER);
    m_busca->SetHint(tx("Nome, telefone ou documento"));
    m_busca->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { buscar_clientes(); });
    auto* buscar = new Button(p, tx("Buscar"));
    buscar->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
    buscar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { buscar_clientes(); });
    m_cliente = new StudioEscolha(p, wxID_ANY);
    m_cliente->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { atualizar(); });
    m_linha_cliente->Add(m_busca, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, esp);
    m_linha_cliente->Add(buscar, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, esp);
    m_linha_cliente->Add(m_cliente, 1, wxALIGN_CENTER_VERTICAL);
    c1->Add(m_linha_cliente, 0, wxEXPAND | wxBOTTOM, esp);
    m_linha_pedido = new wxBoxSizer(wxHORIZONTAL);
    m_pedido = new StudioEscolha(p, wxID_ANY);
    m_pedido->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { atualizar(); });
    m_linha_pedido->Add(m_pedido, 1);
    c1->Add(m_linha_pedido, 0, wxEXPAND | wxBOTTOM, esp);
    auto* l2 = new wxFlexGridSizer(2, FromDIP(4), FromDIP(12));
    l2->AddGrowableCol(1);
    l2->Add(rotulo(p, "Cópias de cada mesa"));
    l2->Add(rotulo(p, "Posição na fila"));
    m_copias = new wxSpinCtrl(p, wxID_ANY, "1", wxDefaultPosition, wxSize(FromDIP(90), -1), wxSP_ARROW_KEYS, 1, 200, 1);
    m_posicao = new StudioEscolha(p, wxID_ANY);
    m_posicao->Append(tx("No fim da fila"));
    m_posicao->Append(tx("No topo (o próximo a sair)"));
    m_posicao->SetSelection(0);
    l2->Add(m_copias);
    l2->Add(m_posicao, 0, wxEXPAND);
    c1->Add(l2, 0, wxEXPAND | wxBOTTOM, FromDIP(14));

    // 2 Mesa, cores e ajustes
    c1->Add(passo(p, "2", "MESA, CORES E AJUSTES"), 0, wxBOTTOM, FromDIP(6));
    auto* l3 = new wxFlexGridSizer(2, FromDIP(4), FromDIP(12));
    l3->AddGrowableCol(0);
    l3->AddGrowableCol(1);
    l3->Add(rotulo(p, "Tipo de mesa"));
    l3->Add(rotulo(p, "Rodar em loop"));
    m_mesa = new StudioEscolha(p, wxID_ANY);
    m_mesa->Append(tx("Qualquer mesa"));
    m_mesa->SetSelection(0);
    m_loop = new StudioEscolha(p, wxID_ANY);
    m_loop->Append(tx("Não: a mesa é limpa à mão"));
    m_loop->SetSelection(0);
    m_loop->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { atualizar(); });
    l3->Add(m_mesa, 0, wxEXPAND);
    l3->Add(m_loop, 0, wxEXPAND);
    c1->Add(l3, 0, wxEXPAND | wxBOTTOM, esp);
    auto* l_esfriar = new wxBoxSizer(wxHORIZONTAL);
    l_esfriar->Add(rotulo(p, "No loop, a mesa esfria até (°C)"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_esfriar = new wxSpinCtrl(p, wxID_ANY, "35", wxDefaultPosition, wxSize(FromDIP(80), -1), wxSP_ARROW_KEYS, 20, 60, 35);
    l_esfriar->Add(m_esfriar, 0, wxALIGN_CENTER_VERTICAL);
    c1->Add(l_esfriar, 0, wxBOTTOM, FromDIP(6));
    c1->Add(rotulo(p, "Filamento de cada cor"), 0);
    m_caixa_cores = new wxBoxSizer(wxVERTICAL);
    for (Cor& cor : m_cores) {
        auto* linha = new wxBoxSizer(wxHORIZONTAL);
        auto* nome = new wxStaticText(p, wxID_ANY, tx(cor.rotulo), wxDefaultPosition, wxSize(FromDIP(150), -1));
        cor.escolha = new StudioEscolha(p, wxID_ANY);
        cor.escolha->Append(tx("O do arquivo (qualquer rolo dessa cor)"));
        cor.escolha->Append(tx("Por tipo e cor (qualquer rolo assim)"));
        cor.escolha->SetSelection(0);
        cor.escolha->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { atualizar(); });
        linha->Add(nome, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        linha->Add(cor.escolha, 1, wxALIGN_CENTER_VERTICAL);
        m_caixa_cores->Add(linha, 0, wxEXPAND | wxTOP, esp);
        auto* linha2 = new wxBoxSizer(wxHORIZONTAL);
        cor.tipo = new StudioEscolha(p, wxID_ANY);
        cor.corn = new StudioEscolha(p, wxID_ANY);
        cor.tipo->SetToolTip(tx("Tipo do filamento"));
        cor.corn->SetToolTip(tx("Cor do filamento, pelos nomes de cor da conta"));
        linha2->AddSpacer(FromDIP(156));
        linha2->Add(cor.tipo, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        linha2->Add(cor.corn, 1, wxALIGN_CENTER_VERTICAL);
        m_caixa_cores->Add(linha2, 0, wxEXPAND | wxTOP, esp);
    }
    if (m_cores.empty())
        m_caixa_cores->Add(rotulo(p, "As cores vêm do arquivo."), 0, wxTOP, esp);
    c1->Add(m_caixa_cores, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
    m_sem_fluxo = new wxCheckBox(p, wxID_ANY, tx("Sem calibração de fluxo"));
    m_sem_linha = new wxCheckBox(p, wxID_ANY, tx("Sem a linha de teste na frente da mesa"));
    m_sem_foto  = new wxCheckBox(p, wxID_ANY, tx("Sem conferir a mesa pela foto"));
    m_sem_nivel = new wxCheckBox(p, wxID_ANY, tx("Sem nivelamento da mesa"));
    for (wxCheckBox* c : {m_sem_fluxo, m_sem_linha, m_sem_foto, m_sem_nivel})
        c1->Add(c, 0, wxTOP, esp);

    // 3 Onde imprimir
    c2->Add(passo(p, "3", "ESTE ARQUIVO E ONDE IMPRIME"), 0, wxBOTTOM, FromDIP(6));
    c2->Add(rotulo(p, "Placas deste projeto (cada placa marcada vira uma mesa)"), 0);
    m_placas = new wxScrolledWindow(p, wxID_ANY, wxDefaultPosition,
                                    wxSize(-1, FromDIP(m_placas_idx.size() > 5 ? 170 : 34 * std::max<size_t>(1, m_placas_idx.size()))),
                                    wxVSCROLL);
    m_placas->SetScrollRate(0, FromDIP(10));
    auto* lp = new wxFlexGridSizer(2, FromDIP(4), FromDIP(12));
    lp->AddGrowableCol(0, 1);
    for (int idx : m_placas_idx) {
        PartPlate* pl = m_plater->get_partplate_list().get_plate(idx);
        const bool pronta = pl && pl->is_slice_result_ready_for_print();
        auto* chk = new wxCheckBox(m_placas, wxID_ANY,
                                   tx("Placa " + std::to_string(idx + 1) + (pronta ? std::string() : std::string(" - ainda não fatiada"))));
        auto* qtd = new wxSpinCtrl(m_placas, wxID_ANY, "1", wxDefaultPosition, wxSize(FromDIP(80), -1), wxSP_ARROW_KEYS, 1, 200, 1);
        qtd->SetToolTip(tx("Quantas mesas desta placa (1 a 200)"));
        qtd->Enable(false);
        chk->Bind(wxEVT_CHECKBOX, [this, qtd](wxCommandEvent& e) { qtd->Enable(e.IsChecked()); atualizar(); });
        lp->Add(chk, 0, wxALIGN_CENTER_VERTICAL);
        auto* lq = new wxBoxSizer(wxHORIZONTAL);
        lq->Add(new wxStaticText(m_placas, wxID_ANY, tx("Quantidade")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        lq->Add(qtd, 0, wxALIGN_CENTER_VERTICAL);
        lp->Add(lq, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(14));
        m_placa_chk.push_back(chk);
        m_placa_qtd.push_back(qtd);
    }
    m_placas->SetSizer(lp);
    m_placas->FitInside();
    c2->Add(m_placas, 0, wxEXPAND | wxTOP | wxBOTTOM, esp);
    m_fatiar_tudo = new Button(p, tx("Fatiar todas as placas"));
    m_fatiar_tudo->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
    m_fatiar_tudo->SetToolTip(tx("Fatia o projeto todo e abre esta janela de novo quando terminar."));
    m_fatiar_tudo->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        EndModal(wxID_CANCEL);
        if (wxGetApp().mainframe) wxGetApp().mainframe->studio_fatiar_tudo_e_abrir();
    });
    c2->Add(m_fatiar_tudo, 0, wxBOTTOM, FromDIP(8));
    c2->Add(rotulo(p, "Onde imprimir"), 0);
    m_onde = new StudioEscolha(p, wxID_ANY);
    m_onde->Append(tx("Qualquer livre (a primeira do modelo do arquivo)"));
    m_onde->Append(tx("Grupo de impressoras"));
    m_onde->Append(tx("Escolher as impressoras"));
    m_onde->SetSelection(0);
    m_onde->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { atualizar(); });
    c2->Add(m_onde, 0, wxEXPAND | wxTOP | wxBOTTOM, esp);
    m_grupo = new StudioEscolha(p, wxID_ANY);
    m_grupo->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { atualizar(); });
    c2->Add(m_grupo, 0, wxEXPAND | wxBOTTOM, esp);
    m_lista = new wxCheckListBox(p, wxID_ANY, wxDefaultPosition, wxSize(-1, FromDIP(170)));
    m_lista->Bind(wxEVT_CHECKLISTBOX, [this](wxCommandEvent&) { atualizar(); });
    c2->Add(m_lista, 0, wxEXPAND | wxBOTTOM, FromDIP(14));

    // 4 Como sai
    c2->Add(passo(p, "4", "COMO SAI"), 0, wxBOTTOM, FromDIP(6));
    m_como = new StudioEscolha(p, wxID_ANY);
    m_como->Append(tx("Liberar cada mesa"));
    m_como->Append(tx("Liberar a ordem"));
    m_como->Append(tx("Sozinho"));
    m_como->SetSelection(0);
    m_como->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { atualizar(); });
    c2->Add(m_como, 0, wxEXPAND | wxBOTTOM, esp);
    m_dica_como = rotulo(p, "");
    c2->Add(m_dica_como, 0, wxEXPAND);

    colunas->Add(c1, 1, wxEXPAND | wxRIGHT, FromDIP(18));
    colunas->Add(c2, 1, wxEXPAND | wxRIGHT, FromDIP(8));
    m_nova->SetSizer(colunas);
    m_paginas->AddPage(m_nova, "nova");
}

void StudioOrdemDialog::montar_juntar(wxWindow* pai)
{
    auto* p = new wxPanel(pai);
    p->SetBackgroundColour(*wxWHITE);
    auto* s = new wxBoxSizer(wxVERTICAL);
    s->Add(rotulo(p, "Ordem aberta"), 0);
    m_ordem = new StudioEscolha(p, wxID_ANY);
    m_ordem->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { atualizar(); });
    s->Add(m_ordem, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(4));
    s->Add(rotulo(p, "Esta placa entra como mais um arquivo da ordem. Mesa, cores, ajustes, onde imprime e\n"
                     "Como sai vêm da ordem."), 0, wxBOTTOM, FromDIP(12));
    s->Add(rotulo(p, "Cópias"), 0);
    m_j_copias = new wxSpinCtrl(p, wxID_ANY, "1", wxDefaultPosition, wxSize(FromDIP(90), -1), wxSP_ARROW_KEYS, 1, 200, 1);
    s->Add(m_j_copias, 0, wxTOP, FromDIP(3));
    p->SetSizer(s);
    m_paginas->AddPage(p, "juntar");
}

void StudioOrdemDialog::encher(const std::string& corpo)
{
    m_chegou = true;
    json j;
    try { j = json::parse(corpo); } catch (...) { j = json::object(); }
    m_pode = j.is_object() && j.value("pode", false);
    if (!m_pode) {
        m_erro_opcoes = texto_de(j, "texto");
        if (m_erro_opcoes.empty()) m_erro_opcoes = "O portal não mandou as opções da Fila da Farm.";
        atualizar();
        return;
    }
    auto lista = [&](const char* k, const char* id, const char* nome) {
        std::vector<Item> r;
        if (j.contains(k) && j[k].is_array()) {
            for (const auto& x : j[k]) {
                if (x.is_object())
                    r.push_back({texto_de(x, id), texto_de(x, nome)});
                else if (x.is_string())
                    r.push_back({x.get<std::string>(), x.get<std::string>()});
            }
        }
        return r;
    };
    m_grupos     = lista("grupos", "id", "nome");
    m_loops      = lista("loops", "id", "nome");
    m_filamentos = lista("filamentos", "id", "nome");
    m_ordens     = lista("ordens", "id", "nome");
    m_pedidos    = lista("pedidos", "id", "nome");
    m_tipos_mesa = lista("tipos_de_mesa", "", "");
    m_tipos_fil.clear();
    m_cores_nome.clear();
    for (const Item& t : lista("tipos_de_filamento", "", "")) m_tipos_fil.push_back(t.nome);
    for (const Item& c : lista("cores", "", "")) m_cores_nome.push_back(c.nome);
    m_imps.clear();
    if (j.contains("impressoras") && j["impressoras"].is_array())
        for (const auto& x : j["impressoras"])
            if (x.is_object())
                m_imps.push_back({texto_de(x, "chave"), texto_de(x, "nome"), texto_de(x, "modelo"), texto_de(x, "estado"),
                                  x.value("online", false)});
    auto estado = [](const Imp& i) {
        if (!i.online) return std::string("desligada");
        if (i.estado == "idle") return std::string("livre");
        if (i.estado == "printing" || i.estado == "preparing") return std::string("imprimindo");
        if (i.estado == "finished") return std::string("mesa com peça");
        if (i.estado == "paused") return std::string("pausada");
        return i.estado.empty() ? std::string("ligada") : i.estado;
    };

    m_ag_imp->Clear();
    m_lista->Clear();
    m_chaves_marcaveis.clear();
    for (const Imp& i : m_imps) {
        const std::string r = i.nome + (i.modelo.empty() ? "" : " (" + i.modelo + ")") + " - " + estado(i);
        m_ag_imp->Append(tx(r));
        m_lista->Append(tx(r));
        m_chaves_marcaveis.push_back(i.chave);
    }
    m_grupo->Clear();
    for (const Item& g : m_grupos) {
        std::string r = g.nome;
        for (const auto& x : j["grupos"])
            if (texto_de(x, "id") == g.id)
                r += " (" + std::to_string(x.value("qtd", 0)) + " impressoras, " + std::to_string(x.value("livres", 0)) + " livres)";
        m_grupo->Append(tx(r));
    }
    if (!m_grupos.empty()) m_grupo->SetSelection(0);
    for (const Item& t : m_tipos_mesa) m_mesa->Append(tx(t.nome));
    for (const Item& l : m_loops) m_loop->Append(tx("Sim, limpando com: " + l.nome));
    for (Cor& cor : m_cores) {
        for (const Item& f : m_filamentos) cor.escolha->Append(tx(f.nome));
        cor.tipo->Clear();
        cor.tipo->Append(tx("Qualquer tipo"));
        int sel = 0;
        for (size_t k = 0; k < m_tipos_fil.size(); ++k) {
            cor.tipo->Append(tx(m_tipos_fil[k]));
            if (m_tipos_fil[k] == cor.tipo_arquivo) sel = (int) k + 1;
        }
        cor.tipo->SetSelection(sel);
        cor.corn->Clear();
        cor.corn->Append(tx("Qualquer cor"));
        for (const std::string& c : m_cores_nome) cor.corn->Append(tx(c));
        cor.corn->SetSelection(0);
    }
    m_pedido->Clear();
    for (const Item& p : m_pedidos) m_pedido->Append(tx(p.nome));
    if (!m_pedidos.empty()) m_pedido->SetSelection(0);
    m_ordem->Clear();
    for (const Item& o : m_ordens) m_ordem->Append(tx(o.nome));
    if (!m_ordens.empty()) m_ordem->SetSelection(0);
    m_nova->FitInside();
    atualizar();
    Layout();
}

std::vector<int> StudioOrdemDialog::placas_marcadas() const
{
    std::vector<int> v;
    if (!m_placas) return v;
    for (size_t k = 0; k < m_placa_chk.size() && k < m_placas_idx.size(); ++k) {
        if (m_placa_chk[k]->GetValue()) v.push_back(m_placas_idx[k]);
    }
    return v;
}

void StudioOrdemDialog::buscar_clientes()
{
    const std::string busca = into_u8(m_busca->GetValue());
    if (busca.size() < 2) return;
    m_cliente->Clear();
    m_cliente->Append(tx("Buscando..."));
    m_cliente->SetSelection(0);
    wxWeakRef<StudioOrdemDialog> eu(this);
    wxGetApp().studio_clientes_da_ordem(busca, [eu](std::string corpo) {
        if (!eu) return;
        eu->m_clientes.clear();
        try {
            for (const auto& c : json::parse(corpo).value("data", json::array()))
                eu->m_clientes.push_back({texto_de(c, "id"), texto_de(c, "nome") + (texto_de(c, "sub").empty() ? "" : " - " + texto_de(c, "sub"))});
        } catch (...) {}
        eu->m_cliente->Clear();
        for (const Item& c : eu->m_clientes) eu->m_cliente->Append(tx(c.nome));
        if (eu->m_clientes.empty()) eu->m_cliente->Append(tx("Nenhum cliente com essa busca"));
        eu->m_cliente->SetSelection(0);
        eu->atualizar();
    });
}

void StudioOrdemDialog::atualizar()
{
    const Modo m = modo();
    m_paginas->ChangeSelection(m == Agora ? 0 : m == Nova ? 1 : 2);
    m_titulo->SetLabel(tx(m == Agora ? "Mochila de Nerd - Imprimir agora" : m == Juntar ? "Mochila de Nerd - Juntar a uma ordem aberta"
                                                                                        : "Mochila de Nerd - Nova ordem de serviço"));
    m_enviar->SetLabel(tx(m == Agora ? "Imprimir agora" : m == Juntar ? "Juntar à ordem" : "Pôr na fila"));

    const int origem = m_origem->GetSelection();
    m_busca->Show(origem == 1);
    m_cliente->Show(origem == 1);
    m_linha_cliente->ShowItems(origem == 1);
    m_linha_pedido->ShowItems(origem == 2);
    m_grupo->Show(m_onde->GetSelection() == 1);
    m_lista->Show(m_onde->GetSelection() == 2);
    m_esfriar->Enable(m_loop->GetSelection() > 0);
    for (Cor& cor : m_cores) {
        const bool por_tipo = cor.escolha && cor.escolha->GetSelection() == 1;
        if (cor.tipo) cor.tipo->Show(por_tipo);
        if (cor.corn) cor.corn->Show(por_tipo);
    }
    bool falta_fatiar = false;
    for (int idx : m_placas_idx) {
        PartPlate* pl = m_plater->get_partplate_list().get_plate(idx);
        if (!pl || !pl->is_slice_result_ready_for_print()) falta_fatiar = true;
    }
    if (m_fatiar_tudo) m_fatiar_tudo->Show(falta_fatiar);
    const std::vector<int> marcadas = placas_marcadas();
    PartPlate* atual = m_plater->get_partplate_list().get_plate(m_placa - 1);
    const char* dicas[] = {"Cada mesa espera alguém liberar, na Fila ou no celular.",
                           "Entra parada: nada sai até alguém tocar em Liberar no portal.",
                           "A Fila manda cada mesa assim que uma impressora estiver pronta."};
    m_dica_como->SetLabel(tx(dicas[std::max(0, m_como->GetSelection())]));

    bool pode = !m_enviando;
    std::string aviso;
    if (!m_chegou) {
        pode  = false;
        aviso = "Buscando as opções no portal...";
    } else if (!m_pode) {
        pode  = false;
        aviso = m_erro_opcoes;
    } else if (m != Nova && !(atual && atual->is_slice_result_ready_for_print())) {
        pode  = false;
        aviso = "A placa " + std::to_string(m_placa) + " ainda não está fatiada.";
    } else if (m == Nova && marcadas.empty()) {
        pode  = false;
        aviso = "Marque ao menos uma placa.";
    } else if (m == Nova && marcadas.size() > 1 && !todas_fatiadas(m_plater)) {
        pode  = false;
        aviso = "Com mais de uma placa, o projeto todo precisa estar fatiado: toque em Fatiar todas as placas.";
    } else if (m == Nova && marcadas.size() == 1 && !(m_plater->get_partplate_list().get_plate(marcadas[0]) &&
                                                      m_plater->get_partplate_list().get_plate(marcadas[0])->is_slice_result_ready_for_print())) {
        pode  = false;
        aviso = "A placa " + std::to_string(marcadas[0] + 1) + " ainda não está fatiada: toque em Fatiar todas as placas.";
    } else if (m == Agora && m_ag_esta->GetValue() && m_ag_imp->GetSelection() < 0) {
        pode  = false;
        aviso = "Escolha a impressora, ou Qualquer livre com a cor.";
    } else if (m == Juntar && m_ordens.empty()) {
        pode  = false;
        aviso = "Não há ordem aberta na Fila da Farm desta conta.";
    } else if (m == Nova && origem == 1 && (m_clientes.empty() || m_cliente->GetSelection() < 0)) {
        pode  = false;
        aviso = "Busque e escolha o cliente da ordem.";
    } else if (m == Nova && origem == 2 && m_pedidos.empty()) {
        pode  = false;
        aviso = "Não há pedido de serviço de impressão em aberto.";
    } else if (m == Nova && m_onde->GetSelection() == 1 && m_grupos.empty()) {
        pode  = false;
        aviso = "Esta conta não tem grupo de impressoras ligado à Farm.";
    } else if (m == Nova && m_onde->GetSelection() == 2) {
        bool alguma = false;
        for (unsigned i = 0; i < m_lista->GetCount(); ++i) alguma = alguma || m_lista->IsChecked(i);
        if (!alguma) { pode = false; aviso = "Marque ao menos uma impressora."; }
    }
    m_enviar->Enable(pode);
    m_aviso->SetLabel(tx(aviso));
    m_aviso->Wrap(FromDIP(880));
    if (m_nova) { m_nova->Layout(); m_nova->FitInside(); }
    Layout();
}

void StudioOrdemDialog::enviar()
{
    if (m_enviando)
        return;
    const Modo m = modo();
    std::vector<std::pair<std::string, std::string>> campos;
    // Nova ordem com várias placas: vai o projeto todo fatiado e o portal tira as desmarcadas (placas_fora)
    const std::vector<int> marcadas = placas_marcadas();
    int indice = m_placa - 1;
    if (m == Nova && marcadas.size() == 1) indice = marcadas[0];
    const bool varias = (m == Nova && marcadas.size() > 1);
    if (varias) {
        std::string fora;
        for (int idx : m_placas_idx) {
            if (std::find(marcadas.begin(), marcadas.end(), idx) == marcadas.end())
                fora += (fora.empty() ? "" : ",") + std::to_string(idx + 1);
        }
        campos.emplace_back("placas_fora", "[[" + fora + "]]");
    } else {
        campos.emplace_back("placa", std::to_string(indice + 1));
    }
    if (m == Agora) {
        campos.emplace_back("acao", "agora");
        const int i = m_ag_imp->GetSelection();
        if (m_ag_esta->GetValue() && i >= 0 && i < (int) m_imps.size()) {
            campos.emplace_back("alvo", "estas");
            campos.emplace_back("impressora", m_imps[i].chave);
        } else {
            campos.emplace_back("alvo", "qualquer");
        }
        campos.emplace_back("copias", std::to_string(m_ag_copias->GetValue()));
    } else if (m == Juntar) {
        const int i = m_ordem->GetSelection();
        if (i < 0 || i >= (int) m_ordens.size()) return;
        campos.emplace_back("acao", "juntar");
        campos.emplace_back("lote", m_ordens[i].id);
        campos.emplace_back("copias", std::to_string(m_j_copias->GetValue()));
    } else {
        campos.emplace_back("acao", "nova");
        campos.emplace_back("nome", into_u8(m_nome->GetValue()));
        const int origem = m_origem->GetSelection();
        campos.emplace_back("origem", origem == 1 ? "cliente" : origem == 2 ? "pedido" : "manual");
        if (origem == 1 && m_cliente->GetSelection() >= 0 && m_cliente->GetSelection() < (int) m_clientes.size())
            campos.emplace_back("cliente_id", m_clientes[m_cliente->GetSelection()].id);
        if (origem == 2 && m_pedido->GetSelection() >= 0 && m_pedido->GetSelection() < (int) m_pedidos.size())
            campos.emplace_back("pedido_id", m_pedidos[m_pedido->GetSelection()].id);
        campos.emplace_back("copias", std::to_string(m_copias->GetValue()));
        // Quantidade por placa ({"9": 3, "12": 6}, número da placa a partir de 1): só vai a que passa de 1.
        {
            nlohmann::json q = nlohmann::json::object();
            for (size_t k = 0; k < m_placa_chk.size() && k < m_placas_idx.size(); ++k)
                if (m_placa_chk[k]->GetValue() && m_placa_qtd[k]->GetValue() > 1)
                    q[std::to_string(m_placas_idx[k] + 1)] = m_placa_qtd[k]->GetValue();
            if (!q.empty()) campos.emplace_back("quantidades", q.dump());
        }
        campos.emplace_back("posicao", m_posicao->GetSelection() == 1 ? "topo" : "fim");
        if (m_mesa->GetSelection() > 0)
            campos.emplace_back("mesa_pedida", into_u8(m_mesa->GetStringSelection()));
        if (m_loop->GetSelection() > 0 && m_loop->GetSelection() - 1 < (int) m_loops.size()) {
            campos.emplace_back("loop_comando", m_loops[m_loop->GetSelection() - 1].id);
            campos.emplace_back("loop_temp", std::to_string(m_esfriar->GetValue()));
        }
        if (m_sem_fluxo->GetValue()) campos.emplace_back("sem_fluxo", "1");
        if (m_sem_linha->GetValue()) campos.emplace_back("sem_linha_teste", "1");
        if (m_sem_foto->GetValue())  campos.emplace_back("sem_conferir_mesa", "1");
        if (m_sem_nivel->GetValue()) campos.emplace_back("sem_nivelamento", "1");
        for (const Cor& cor : m_cores) {
            const int s = cor.escolha ? cor.escolha->GetSelection() : 0;
            if (s == 1) {
                const int t = cor.tipo ? cor.tipo->GetSelection() : 0;
                const int c = cor.corn ? cor.corn->GetSelection() : 0;
                campos.emplace_back("tipo:" + cor.chave, t > 0 && t - 1 < (int) m_tipos_fil.size() ? m_tipos_fil[t - 1] : "");
                campos.emplace_back("corn:" + cor.chave, c > 0 && c - 1 < (int) m_cores_nome.size() ? m_cores_nome[c - 1] : "");
            } else if (s > 1 && s - 2 < (int) m_filamentos.size()) {
                campos.emplace_back("cor:" + cor.chave, m_filamentos[s - 2].id);
            }
        }
        const int onde = m_onde->GetSelection();
        if (onde == 1 && m_grupo->GetSelection() >= 0 && m_grupo->GetSelection() < (int) m_grupos.size()) {
            campos.emplace_back("alvo", "grupo");
            campos.emplace_back("grupo", m_grupos[m_grupo->GetSelection()].id);
        } else if (onde == 2) {
            campos.emplace_back("alvo", "estas");
            for (unsigned i = 0; i < m_lista->GetCount() && i < m_chaves_marcaveis.size(); ++i)
                if (m_lista->IsChecked(i)) campos.emplace_back("impressora", m_chaves_marcaveis[i]);
        } else {
            campos.emplace_back("alvo", "qualquer");
        }
        const char* como[] = {"mesa", "lote", "sozinho"};
        campos.emplace_back("como_sai", como[std::max(0, std::min(2, m_como->GetSelection()))]);
    }

    // Como no Enviar da Bambu: grava a placa fatiada num .3mf temporário com o G-code dentro.
    if (m_plater->send_gcode(varias ? PLATE_ALL_IDX : indice) < 0) {
        MessageDialog dlg(this, _L("Abnormal print file data. Please slice again"), _L("Send Failed"), wxOK | wxICON_ERROR);
        dlg.ShowModal();
        return;
    }
    PrintPrepareData dados;
    m_plater->get_print_job_data(&dados);

    m_enviando = true;
    atualizar();
    m_enviar->SetLabel(tx("Mandando..."));
    // 1.12.27 (Hugo): o arquivo leva o nome da placa (projeto - placa, ou projeto_plate_N)
    std::string nome_arq = m_nome_projeto.empty() ? std::string("placa") : m_nome_projeto;
    {
        auto& pl_lista = m_plater->get_partplate_list();
        const int idx = pl_lista.get_curr_plate_index();
        PartPlate* pl = pl_lista.get_plate(idx);
        nome_arq = StudioMochilaPanel::nome_do_envio(nome_arq, pl ? pl->get_plate_name() : std::string(), idx + 1);
        for (char& c : nome_arq)
            if (c == '/' || c == '\\' || c == ':') c = '-';
    }
    const std::string arquivo = nome_arq + ".3mf";
    wxWeakRef<StudioOrdemDialog> eu(this);
    wxGetApp().studio_mandar_ordem(dados._3mf_path.string(), arquivo, campos, [eu](bool ok, std::string msg) {
        if (!eu) {
            MessageDialog dlg(wxGetApp().mainframe, tx(msg), tx("Mochila de Nerd"), wxOK | (ok ? wxICON_INFORMATION : wxICON_ERROR));
            dlg.ShowModal();
            return;
        }
        eu->m_enviando = false;
        MessageDialog dlg(eu, tx(msg), tx("Mochila de Nerd"), wxOK | (ok ? wxICON_INFORMATION : wxICON_ERROR));
        dlg.ShowModal();
        if (ok)
            eu->EndModal(wxID_OK);
        else
            eu->atualizar();
    });
}

// ---- Os pedidos ao portal (1.12.05) -----------------------------------------------------------------------------

void GUI_App::studio_opcoes_da_ordem(std::function<void(bool, std::string)> fim)
{
    auto nuvem = nuvem_da_ordem();
    const std::string token = nuvem ? nuvem->get_access_token() : "";
    if (!nuvem || token.empty()) {
        fim(false, "Entre com a conta dos Mochileiros para mandar pela Mochila de Nerd.");
        return;
    }
    Http::get(nuvem->get_cloud_service_host() + "/api/v1/farm/opcoes")
        .header("Authorization", "Bearer " + token)
        .timeout_connect(8)
        .timeout_max(40)
        .on_complete([this, fim](std::string body, unsigned) { CallAfter([fim, body]() { fim(true, body); }); })
        .on_error([this, fim](std::string body, std::string, unsigned status) {
            std::string msg = status == 401 ? "Entre de novo com a conta dos Mochileiros."
                                            : (status == 0 ? "Sem conexão com o portal agora." : "O portal não respondeu às opções da ordem.");
            CallAfter([fim, msg]() { fim(false, msg); });
        })
        .perform();
}

void GUI_App::studio_clientes_da_ordem(const std::string& busca, std::function<void(std::string)> fim)
{
    auto nuvem = nuvem_da_ordem();
    const std::string token = nuvem ? nuvem->get_access_token() : "";
    if (!nuvem || token.empty()) {
        fim("{}");
        return;
    }
    Http::get(nuvem->get_cloud_service_host() + "/api/v1/farm/clientes?q=" + Http::url_encode(busca))
        .header("Authorization", "Bearer " + token)
        .timeout_connect(8)
        .timeout_max(20)
        .on_complete([this, fim](std::string body, unsigned) { CallAfter([fim, body]() { fim(body); }); })
        .on_error([this, fim](std::string, std::string, unsigned) { CallAfter([fim]() { fim("{}"); }); })
        .perform();
}

void GUI_App::studio_mandar_ordem(const std::string& caminho_3mf, const std::string& nome_arquivo,
                                  const std::vector<std::pair<std::string, std::string>>& campos,
                                  std::function<void(bool, std::string)> fim)
{
    studio_mandar_ordem_com_corpo(caminho_3mf, nome_arquivo, campos,
                                  [fim](bool ok, std::string msg, std::string) { fim(ok, msg); });
}

// 1.12.10: a ordem devolve também o lote e as mesas (tarefas), para a fila deste computador acompanhar cada peça.
void GUI_App::studio_situacao_da_farm(const std::string& lote, const std::string& tarefas,
                                      std::function<void(bool, std::string)> fim)
{
    auto nuvem = nuvem_da_ordem();
    const std::string token = nuvem ? nuvem->get_access_token() : "";
    if (!nuvem || token.empty()) {
        fim(false, "");
        return;
    }
    Http::get(nuvem->get_cloud_service_host() + "/api/v1/farm/situacao?lote=" + Http::url_encode(lote) +
              "&tarefas=" + Http::url_encode(tarefas))
        .header("Authorization", "Bearer " + token)
        .timeout_connect(8)
        .timeout_max(20)
        .on_complete([this, fim](std::string body, unsigned) { CallAfter([fim, body]() { fim(true, body); }); })
        .on_error([this, fim](std::string, std::string, unsigned) { CallAfter([fim]() { fim(false, ""); }); })
        .perform();
}

void GUI_App::studio_mandar_ordem_com_corpo(const std::string& caminho_3mf, const std::string& nome_arquivo,
                                            const std::vector<std::pair<std::string, std::string>>& campos,
                                            std::function<void(bool, std::string, std::string)> fim)
{
    auto nuvem = nuvem_da_ordem();
    const std::string token = nuvem ? nuvem->get_access_token() : "";
    if (!nuvem || token.empty()) {
        fim(false, "Entre com a conta dos Mochileiros para mandar pela Mochila de Nerd.", "");
        return;
    }
    auto http = Http::post(nuvem->get_cloud_service_host() + "/api/v1/farm/ordem");
    http.header("Authorization", "Bearer " + token).timeout_connect(10).timeout_max(300);
    for (const auto& kv : campos)
        http.form_add(kv.first, kv.second);
    http.form_add_file("arquivo", boost::filesystem::path(caminho_3mf), nome_arquivo)
        .on_complete([this, fim](std::string body, unsigned) {
            bool ok = false;
            std::string msg = "O portal não respondeu do jeito esperado.";
            try {
                auto j = json::parse(body);
                ok  = j.value("ok", false);
                msg = texto_de(j, "texto");
                if (msg.empty()) msg = texto_de(j, "message");
                if (msg.empty()) msg = ok ? "Na Fila da Farm." : "O portal não aceitou.";
            } catch (...) {}
            CallAfter([fim, ok, msg, body]() { fim(ok, msg, body); });
        })
        .on_error([this, fim](std::string body, std::string, unsigned status) {
            std::string msg = status == 401 ? "Entre de novo com a conta dos Mochileiros."
                                            : (status == 0 ? "Sem conexão com o portal agora." : "O portal não aceitou o envio.");
            try { const std::string t = texto_de(json::parse(body), "texto"); if (!t.empty()) msg = t; } catch (...) {}
            CallAfter([fim, msg]() { fim(false, msg, ""); });
        })
        .perform();
}

// ---- Versão nova (1.12.05, Hugo 17/12/2026: "o próprio sistema avisasse que tem uma versão nova no portal para baixar,
// e ele baixar direto do studio"). O portal diz a versão publicada em Plataformas; o Studio compara com a sua, oferece
// Baixar e instalar / Lembrar amanhã / Pular esta versão e baixa o instalador do próprio portal.

void GUI_App::studio_procurar_versao_nova(bool pela_pessoa)
{
    std::string portal = studio_endereco_do_portal();
    if (portal.empty())
        portal = "https://mochiladenerd.com.br";
    Http::get(portal + "/studio/api/v1/versao")
        .timeout_connect(8)
        .timeout_max(20)
        .on_complete([this, pela_pessoa](std::string body, unsigned) {
            std::string versao, link;
            std::vector<std::string> notas;
            try {
                auto j = json::parse(body);
                versao = texto_de(j, "versao");
#if defined(_WIN32)
                link = texto_de(j, "windows");
#elif defined(__APPLE__)
                link = texto_de(j, "mac");
#else
                link = texto_de(j, "linux");
#endif
                for (const auto& n : j.value("notas", json::array()))
                    if (n.is_string()) notas.push_back(n.get<std::string>());
            } catch (...) {}
            CallAfter([this, pela_pessoa, versao, link, notas]() {
                const bool mais_nova = !versao.empty() && partes_da_versao(versao) > partes_da_versao(STUDIO_VERSION);
                if (!mais_nova || link.empty()) {
                    if (pela_pessoa) {
                        MessageDialog dlg(mainframe, tx("Você está na versão mais nova: " + studio_versao_na_tela() + "."),
                                          tx("Studio dos Mochileiros"), wxOK | wxICON_INFORMATION);
                        dlg.ShowModal();
                    }
                    return;
                }
                studio_versao_nova = versao;
                if (mainframe)
                    mainframe->studio_mostrar_versao_nova(versao);
                if (!pela_pessoa) {
                    if (app_config->get("studio_versao_pulada") == versao)
                        return;
                    const std::string lembrar = app_config->get("studio_lembrar_versao_em");
                    if (!lembrar.empty() && std::atoll(lembrar.c_str()) > (long long) std::time(nullptr))
                        return;
                }
                std::string texto = "Você está na " + studio_versao_na_tela() + " e já existe a " + versao + " no portal.";
                if (!notas.empty()) {
                    texto += "\n\nO que mudou:";
                    for (size_t i = 0; i < notas.size() && i < 8; ++i)
                        texto += "\n- " + notas[i];
                }
                wxMessageDialog dlg(mainframe, tx(texto), tx("Versão nova do Studio"), wxYES_NO | wxCANCEL | wxICON_INFORMATION);
                dlg.SetYesNoCancelLabels(tx("Baixar e instalar"), tx("Lembrar amanhã"), tx("Pular esta versão"));
                const int r = dlg.ShowModal();
                if (r == wxID_YES) {
                    studio_baixar_versao(link, versao);
                } else if (r == wxID_NO) {
                    app_config->set("studio_lembrar_versao_em", std::to_string((long long) std::time(nullptr) + 24 * 3600));
                    app_config->save();
                } else {
                    app_config->set("studio_versao_pulada", versao);
                    app_config->save();
                }
            });
        })
        .on_error([this, pela_pessoa](std::string, std::string, unsigned) {
            if (!pela_pessoa) return;
            CallAfter([this]() {
                MessageDialog dlg(mainframe, tx("Não deu para falar com o portal agora. Confira a internet."),
                                  tx("Studio dos Mochileiros"), wxOK | wxICON_WARNING);
                dlg.ShowModal();
            });
        })
        .perform();
}

void GUI_App::studio_baixar_versao(const std::string& url, const std::string& versao)
{
#if defined(_WIN32)
    const std::string ext = ".exe";
#elif defined(__APPLE__)
    const std::string ext = ".zip";
#else
    const std::string ext = ".deb";
#endif
    const std::string destino = into_u8(wxStandardPaths::Get().GetTempDir()) + "/studio-dos-mochileiros-" + versao + ext;
    auto cancelado = std::make_shared<bool>(false);
    auto* barra = new wxProgressDialog(tx("Baixando o Studio " + versao), tx("Baixando o instalador do portal..."), 100, mainframe,
                                       wxPD_CAN_ABORT | wxPD_APP_MODAL | wxPD_AUTO_HIDE | wxPD_ELAPSED_TIME);
    wxWeakRef<wxProgressDialog> fraca(barra);
    Http::get(url)
        .size_limit(1024 * 1024 * 1024)
        .timeout_connect(15)
        .timeout_max(3600)
        .on_progress([this, fraca, cancelado](Http::Progress p, bool& cancelar) {
            cancelar = *cancelado;
            if (p.dltotal == 0) return;
            const int pct = int(p.dlnow * 99 / p.dltotal);
            CallAfter([fraca, cancelado, pct]() {
                if (fraca && !fraca->Update(pct)) *cancelado = true;
            });
        })
        .on_complete([this, fraca, destino, versao](std::string body, unsigned) {
            bool gravou = false;
            try {
                boost::nowide::ofstream f(destino, std::ios::binary);
                f.write(body.data(), body.size());
                gravou = f.good();
            } catch (...) {}
            CallAfter([this, fraca, destino, versao, gravou]() {
                if (fraca) fraca->Destroy();
                if (!gravou) {
                    MessageDialog dlg(mainframe, tx("Não deu para gravar o instalador em " + destino + "."), tx("Versão nova"), wxOK | wxICON_ERROR);
                    dlg.ShowModal();
                    return;
                }
#if defined(_WIN32)
                const std::string como = "O instalador da " + versao + " vai abrir. Feche o Studio quando ele pedir, para terminar a troca.";
#elif defined(__APPLE__)
                const std::string como = "O arquivo da " + versao + " vai abrir. Arraste o Studio dos Mochileiros para Aplicativos e troque o antigo.";
#else
                const std::string como = "O pacote da " + versao + " vai abrir no instalador de programas do Linux.";
#endif
                MessageDialog dlg(mainframe, tx(como), tx("Versão nova"), wxOK | wxICON_INFORMATION);
                dlg.ShowModal();
#if defined(_WIN32)
                wxExecute(tx("\"" + destino + "\""), wxEXEC_ASYNC);
#else
                wxLaunchDefaultApplication(tx(destino));
#endif
            });
        })
        .on_error([this, fraca, cancelado](std::string, std::string erro, unsigned) {
            CallAfter([this, fraca, cancelado, erro]() {
                if (fraca) fraca->Destroy();
                if (*cancelado) return;
                MessageDialog dlg(mainframe, tx("O download parou: " + erro), tx("Versão nova"), wxOK | wxICON_ERROR);
                dlg.ShowModal();
            });
        })
        .perform();
}

}} // namespace Slic3r::GUI
