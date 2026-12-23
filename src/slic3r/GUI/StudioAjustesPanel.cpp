#include "StudioTema.hpp"
#include "StudioAjustesPanel.hpp"

#include <algorithm>
#include <map>

#include <wx/stattext.h>
#include <wx/statline.h>
#include <wx/wrapsizer.h>

#include "GUI_App.hpp"
#include "I18N.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/CheckBox.hpp"
#include "Widgets/Label.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"

namespace Slic3r { namespace GUI {

namespace {

wxString tx(const std::string& s) { return wxString::FromUTF8(s.c_str()); }

const wxColour LARANJA(234, 115, 23);
const wxColour CINZA(140, 140, 140);

wxStaticText* texto(wxWindow* pai, const wxString& t, const wxFont& fonte, const wxColour& cor = wxNullColour)
{
    auto* s = new wxStaticText(pai, wxID_ANY, t);
    s->SetFont(fonte);
    if (cor.IsOk()) s->SetForegroundColour(cor);
    return s;
}

// O nome da configuração como aparece no processo ("Altura da camada"), com a chave do Orca para quem procura.
wxString nome_da_chave(const std::string& chave)
{
    const ConfigOptionDef* def = print_config_def.get(chave);
    if (def && !def->label.empty())
        return _(def->label) + " (" + tx(chave) + ")";
    return tx(chave);
}

} // namespace

StudioAjustesPanel::StudioAjustesPanel(wxWindow* parent) : wxPanel(parent, wxID_ANY)
{
    m_sizer = new wxBoxSizer(wxVERTICAL);
    SetSizer(m_sizer);
    wxGetApp().studio_painel_de_ajustes(this, [this]() { CallAfter([this]() { redesenhar(); }); });
    redesenhar();
}

StudioAjustesPanel::~StudioAjustesPanel()
{
    wxGetApp().studio_painel_de_ajustes(nullptr, {});
}

void StudioAjustesPanel::redesenhar()
{
    bool        chegou = false;
    std::string erro;
    const auto  lista   = wxGetApp().studio_lista_de_ajustes(&chegou, &erro);
    const auto  ligados = wxGetApp().studio_ajustes_ligados();
    const auto  finais  = wxGetApp().studio_valores_finais();
    if (!chegou && !m_pediu_lista) {
        m_pediu_lista = true;
        wxGetApp().studio_ajustes_listar();
    }

    Freeze();
    m_sizer->Clear(true);
    const int b = FromDIP(6);
    // A barra do processo é estreita: tudo quebra na largura que ela tiver (o quadro vai em linhas, não em colunas).
    // (a página do processo é mais larga que a parte à vista, então a conta fica num teto seguro)
    int largura = GetParent() ? GetParent()->GetClientSize().x - FromDIP(60) : 0;
    if (largura < FromDIP(260) || largura > FromDIP(330)) largura = FromDIP(330);

    // Cabeçalho
    auto* topo = new wxBoxSizer(wxHORIZONTAL);
    topo->Add(texto(this, tx("Ajustes do Nerd"), Label::Head_14), 0, wxALIGN_CENTER_VERTICAL);
    topo->AddStretchSpacer();
    auto* atualizar = new Button(this, tx("Atualizar a lista"));
    atualizar->SetStyle(ButtonStyle::Regular, ButtonType::Window);
    atualizar->Bind(wxEVT_BUTTON, [](wxCommandEvent&) { wxGetApp().studio_ajustes_listar(); });
    topo->Add(atualizar, 0, wxALIGN_CENTER_VERTICAL);
    m_sizer->Add(topo, 0, wxEXPAND | wxALL, b);
    // 1.12.03: a aba "Mochila de Nerd 3D" explica o que são os Ajustes do Nerd antes da lista.
    auto* sobre = texto(this, tx("Os Ajustes do Nerd são receitas prontas da equipe da Mochila de Nerd: por cima do seu perfil, "
                                 "trocam só o que faz diferença para aquele filamento ou impressora, e a peça sai como a "
                                 "nossa sai aqui na Farm. Vêm do portal e se atualizam sozinhos."),
                        Label::Body_13);
    sobre->Wrap(largura);
    m_sizer->Add(sobre, 0, wxLEFT | wxRIGHT | wxBOTTOM, b);
    auto* expl = texto(this, tx("Ligue um ou mais. Juntos, só os que combinam com outros. Na mesma configuração vale a "
                                "maior prioridade; no empate, o ligado por último."),
                       Label::Body_13, CINZA);
    expl->Wrap(largura);
    m_sizer->Add(expl, 0, wxLEFT | wxRIGHT | wxBOTTOM, b);
    if (!wxGetApp().studio_aviso_do_painel.empty()) {
        auto* av = texto(this, tx(wxGetApp().studio_aviso_do_painel), Label::Body_13, LARANJA);
        av->Wrap(largura);
        m_sizer->Add(av, 0, wxLEFT | wxRIGHT | wxBOTTOM, b);
    }

    // A lista: os do portal e, se a lista não veio, ao menos os ligados.
    std::vector<GUI_App::StudioAjusteDaLista> itens = lista;
    for (const auto& a : ligados)
        if (std::none_of(itens.begin(), itens.end(), [&a](const GUI_App::StudioAjusteDaLista& i) { return i.id == a.id; })) {
            GUI_App::StudioAjusteDaLista i;
            i.id = a.id; i.nome = a.nome; i.versao = a.versao; i.prioridade = a.prioridade; i.combina = a.combina;
            itens.push_back(i);
        }
    std::stable_sort(itens.begin(), itens.end(), [](const auto& x, const auto& y) { return x.prioridade > y.prioridade; });
    std::map<int, std::string> nomes;
    for (const auto& i : itens) nomes[i.id] = i.nome;
    const bool equipe = !ligados.empty() && ligados.front().equipe;

    if (itens.empty()) {
        m_sizer->Add(texto(this, tx(!chegou ? "Buscando os Ajustes do Nerd..." : (!erro.empty() ? erro : "Ainda não há Ajustes do Nerd liberados.")),
                           Label::Body_14, CINZA), 0, wxALL, b);
    }
    for (const auto& i : itens) {
        const auto lig = std::find_if(ligados.begin(), ligados.end(), [&i](const GUI_App::StudioAjuste& a) { return a.id == i.id; });
        const bool ligado = lig != ligados.end();
        auto* linha = new wxBoxSizer(wxHORIZONTAL);
        auto* caixa = new ::CheckBox(this);
        caixa->SetValue(ligado);
        const int id = i.id;
        caixa->Bind(wxEVT_TOGGLEBUTTON, [caixa, id](wxCommandEvent& e) {
            if (caixa->GetValue()) wxGetApp().studio_ajuste_ativar(id);
            else wxGetApp().studio_ajuste_desligar_um(id);
            e.Skip();
        });
        linha->Add(caixa, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, b);
        auto* col = new wxBoxSizer(wxVERTICAL);
        auto* nome = texto(this, tx(i.nome) + " v" + std::to_string(i.versao), Label::Head_13);
        nome->Wrap(largura - FromDIP(40));
        col->Add(nome, 0);
        // os selos numa linha só, embaixo do nome
        auto* selos = new wxWrapSizer(wxHORIZONTAL);
        bool primeiro = true;
        auto selo = [&](const std::string& t, const wxColour& cor) {
            selos->Add(texto(this, tx((primeiro ? "" : "  ·  ") + t), Label::Body_12, cor), 0, wxALIGN_CENTER_VERTICAL);
            primeiro = false;
        };
        if (ligado) selo("Ligado", LARANJA);
        if (i.combina) selo("Combina com outros", LARANJA);
        selo("Prioridade " + std::to_string(i.prioridade), CINZA);
        if (i.testado) selo("Testado", CINZA);
        if (i.rascunho) selo("Rascunho", CINZA);
        col->Add(selos, 0, wxTOP, FromDIP(1));
        if (!i.descricao.empty()) {
            auto* d = texto(this, tx(i.descricao), Label::Body_12, CINZA);
            d->Wrap(largura - FromDIP(40));
            col->Add(d, 0, wxTOP, FromDIP(2));
        }
        linha->Add(col, 1, wxALIGN_CENTER_VERTICAL);
        if (ligado && lig->equipe) {
            auto* enviar = new Button(this, tx("Mandar de volta ao portal"));
            enviar->SetStyle(ButtonStyle::Confirm, ButtonType::Window);
            enviar->SetToolTip(tx("Grava no portal, como versão nova (em rascunho), os valores que estão agora nos campos do "
                                  "processo, nas configurações deste ajuste."));
            enviar->Bind(wxEVT_BUTTON, [enviar, id](wxCommandEvent&) {
                enviar->SetLabel(tx("Mandando..."));
                enviar->Disable();
                wxGetApp().studio_ajuste_enviar(id);
            });
            linha->Add(enviar, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, b);
        }
        m_sizer->Add(linha, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, b);
    }

    // O quadro do que muda
    m_sizer->Add(new wxStaticLine(this), 0, wxEXPAND | wxALL, b);
    if (finais.empty()) {
        m_sizer->Add(texto(this, tx("Nenhum ajuste ligado: vale o perfil da marca."), Label::Body_14, CINZA), 0, wxALL, b);
    } else {
        m_sizer->Add(texto(this, tx(equipe ? "O que os ajustes trocam (equipe: os valores estão nos campos do processo)"
                                           : "O que os ajustes trocam quando você fatia"),
                           Label::Head_14), 0, wxALL, b);
        const DynamicPrintConfig* perfil = wxGetApp().preset_bundle ? &wxGetApp().preset_bundle->prints.get_selected_preset().config : nullptr;
        auto* grade = new wxBoxSizer(wxVERTICAL);
        for (const auto& kv : finais) {
            const ConfigOption* o = perfil ? perfil->option(kv.first) : nullptr;
            // 1ª linha: a configuração; 2ª: perfil -> final (de qual ajuste) e, riscado, o que perdeu
            auto* nome = texto(this, nome_da_chave(kv.first), Label::Head_13);
            nome->Wrap(largura);
            grade->Add(nome, 0, wxTOP, FromDIP(6));
            auto* val = new wxWrapSizer(wxHORIZONTAL);
            val->Add(texto(this, tx("Perfil: " + (o ? o->serialize() : std::string("-")) + "   ->   "), Label::Body_13, CINZA), 0, wxALIGN_CENTER_VERTICAL);
            val->Add(texto(this, tx(kv.second.valor), Label::Head_13, LARANJA), 0, wxALIGN_CENTER_VERTICAL);
            val->Add(texto(this, tx("  (" + nomes[kv.second.ajuste] + ")"), Label::Body_13), 0, wxALIGN_CENTER_VERTICAL);
            for (const auto& p : kv.second.perdedores) {
                wxFont riscada = Label::Body_12;
                riscada.SetStrikethrough(true);
                auto* r = texto(this, tx("   " + p.second + " (" + nomes[p.first] + ")"), riscada, CINZA);
                r->SetToolTip(tx("Perdeu para \"" + nomes[kv.second.ajuste] + "\" (prioridade maior ou ligado depois)"));
                val->Add(r, 0, wxALIGN_CENTER_VERTICAL);
            }
            grade->Add(val, 0, wxLEFT, FromDIP(10));
        }
        m_sizer->Add(grade, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, b);
    }

    wxGetApp().UpdateDarkUIWin(this); studio_tema_vivo(this);
    Layout();
    Thaw();
    if (wxWindow* p = GetParent()) {
        p->Layout();
        if (wxWindow* pp = p->GetParent()) pp->Layout();
    }
}

}} // namespace Slic3r::GUI
