#include "StudioTema.hpp"
#include "StudioEscolha.hpp"
#include "StudioImprimirDialog.hpp"

#include <wx/display.h>
#include <wx/scrolwin.h>
#include <wx/settings.h>
#include <cctype>
#include "DeviceCore/DevConfigUtil.h"
#include "libslic3r/PresetBundle.hpp"

#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>

#include <wx/checklst.h>
#include <wx/checkbox.h>
#include <wx/utils.h>
#include <wx/button.h>
#include <ctime>
#include <cstdlib>
#include <wx/choice.h>
#include <wx/gauge.h>
#include <wx/spinctrl.h>
#include <wx/image.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/statline.h>
#include <wx/panel.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/weakref.h>

#include <boost/filesystem.hpp>
#include <nlohmann/json.hpp>

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "Plater.hpp"
#include "PartPlate.hpp"
#include "Jobs/PrintJob.hpp"
#include "DeviceManager.hpp"
#include "DeviceCore/DevManager.h"
#include "slic3r/Utils/NetworkAgent.hpp"
#include "StudioMarcas.hpp"
#include "StudioHoras.hpp"
#include "StudioMochilaPanel.hpp"
#include "StudioOrdemDialog.hpp"
#include "StudioPedidosMN.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/Label.hpp"
#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Utils.hpp"
#include "libslic3r/GCode/ThumbnailData.hpp"

namespace Slic3r { namespace GUI {

using json = nlohmann::json;
namespace fs = boost::filesystem;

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

const wxColour CINZA(110, 110, 110);
const wxColour LARANJA(240, 122, 16);

// A miniatura da placa fatiada (a mesma do Imprimir placa); vem de baixo para cima.
wxBitmap miniatura(PartPlate* placa, int lado)
{
    wxImage img(lado, lado);
    img.SetRGB(wxRect(0, 0, lado, lado), 241, 242, 244);
    if (placa) {
        ThumbnailData& d = placa->thumbnail_data;
        if (d.width > 0 && d.height > 0 && d.pixels.size() >= size_t(4) * d.width * d.height) {
            wxImage m(d.width, d.height);
            m.InitAlpha();
            for (unsigned int r = 0; r < d.height; ++r) {
                const unsigned int rr = (d.height - 1 - r) * d.width;
                for (unsigned int c = 0; c < d.width; ++c) {
                    const unsigned char* px = d.pixels.data() + 4 * (rr + c);
                    m.SetRGB(c, r, px[0], px[1], px[2]);
                    m.SetAlpha(c, r, px[3]);
                }
            }
            img = m.Scale(lado, lado, wxIMAGE_QUALITY_HIGH);
        }
    }
    return wxBitmap(img);
}

std::string situacao_do_portal(const std::string& estado, bool online)
{
    if (!online) return "desligada";
    if (estado == "idle") return "livre";
    if (estado == "printing" || estado == "preparing") return "imprimindo";
    if (estado == "finished") return "mesa com peça";
    if (estado == "paused") return "pausada";
    // 1.12.16 (Hugo, 21/12/2026): "cancelled" é a última que foi cancelada: a impressora está livre
    if (estado == "cancelled" || estado == "canceled" || estado == "stopped") return "livre";
    if (estado == "failed" || estado == "error") return "com erro na última";
    if (estado == "offline") return "desligada";
    return estado.empty() ? "ligada" : estado;
}



// ---- 1.12.20: a barra de progresso do "Pôr no pedido" (Hugo, 22/12/2026: "quando eu mandar pôr na mesa, poderia ter
// uma barra de progresso para eu ver a evolução, pois às vezes demora muito"; "coloque barra de rolagem"). Janela solta,
// sem travar o Studio: a lista das placas fica numa caixa de altura fixa que rola e acompanha a placa que está subindo.
class ProgressoMN : public wxDialog
{
public:
    bool parar{false};

    ProgressoMN(wxWindow* pai, const std::string& titulo, const std::vector<std::string>& nomes)
        : wxDialog(pai, wxID_ANY, wxString::FromUTF8("Imprimir na Mochila de Nerd"), wxDefaultPosition, wxDefaultSize,
                   wxCAPTION | wxCLOSE_BOX | wxFRAME_FLOAT_ON_PARENT)
    {
        SetBackgroundColour(*wxWHITE);
        auto* raiz = new wxBoxSizer(wxVERTICAL);
        auto* t = new wxStaticText(this, wxID_ANY, wxString::FromUTF8(titulo));
        t->SetFont(t->GetFont().Bold().Scaled(1.2f));
        raiz->Add(t, 0, wxALL, FromDIP(14));
        raiz->Add(new wxStaticLine(this), 0, wxEXPAND);
        auto* l1 = new wxBoxSizer(wxHORIZONTAL);
        m_conta = new wxStaticText(this, wxID_ANY, wxEmptyString);
        m_conta->SetFont(m_conta->GetFont().Bold());
        l1->Add(m_conta, 1, wxALIGN_CENTER_VERTICAL);
        m_falta = new wxStaticText(this, wxID_ANY, wxEmptyString);
        m_falta->SetForegroundColour(wxColour(102, 102, 119));
        l1->Add(m_falta, 0, wxALIGN_CENTER_VERTICAL);
        raiz->Add(l1, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
        m_geral = new wxGauge(this, wxID_ANY, 1000, wxDefaultPosition, wxSize(-1, FromDIP(12)));
        raiz->Add(m_geral, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14) / 2 + 2);

        m_lista = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(500), FromDIP(250)), wxVSCROLL | wxBORDER_SIMPLE);
        m_lista->SetScrollRate(0, FromDIP(8));
        m_lista->SetBackgroundColour(*wxWHITE);
        auto* ls = new wxBoxSizer(wxVERTICAL);
        for (size_t k = 0; k < nomes.size(); ++k) {
            auto* lin = new wxPanel(m_lista, wxID_ANY);
            auto* h = new wxBoxSizer(wxHORIZONTAL);
            auto* n = new wxStaticText(lin, wxID_ANY, wxString::FromUTF8(nomes[k]), wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
            n->SetMinSize(wxSize(FromDIP(150), -1));
            h->Add(n, 1, wxALIGN_CENTER_VERTICAL);
            auto* g = new wxGauge(lin, wxID_ANY, 1000, wxDefaultPosition, wxSize(FromDIP(110), FromDIP(6)));
            g->Hide();
            h->Add(g, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));
            auto* st = new wxStaticText(lin, wxID_ANY, wxString::FromUTF8("na vez"));
            st->SetForegroundColour(wxColour(136, 136, 153));
            st->SetMinSize(wxSize(FromDIP(110), -1));
            h->Add(st, 0, wxALIGN_CENTER_VERTICAL);
            auto* b = new wxBoxSizer(wxVERTICAL);
            b->Add(h, 0, wxEXPAND | wxALL, FromDIP(6));
            lin->SetSizer(b);
            ls->Add(lin, 0, wxEXPAND);
            if (k + 1 < nomes.size()) ls->Add(new wxStaticLine(m_lista), 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(6));
            m_linhas.push_back({lin, g, st});
        }
        m_lista->SetSizer(ls);
        m_lista->FitInside();
        // Quem rola a lista para de ser acompanhado até voltar ao fim
        auto rolou = [this](wxEvent& e) {
            e.Skip();
            CallAfter([this]() {
                int ppu = 1;
                m_lista->GetScrollPixelsPerUnit(nullptr, &ppu);
                const int topo = m_lista->GetViewStart().y * ppu;
                m_seguir = topo + m_lista->GetClientSize().y >= m_lista->GetVirtualSize().y - FromDIP(4);
            });
        };
        m_lista->Bind(wxEVT_SCROLLWIN_THUMBTRACK, rolou);
        m_lista->Bind(wxEVT_SCROLLWIN_THUMBRELEASE, rolou);
        m_lista->Bind(wxEVT_SCROLLWIN_LINEUP, rolou);
        m_lista->Bind(wxEVT_SCROLLWIN_LINEDOWN, rolou);
        m_lista->Bind(wxEVT_SCROLLWIN_PAGEUP, rolou);
        m_lista->Bind(wxEVT_SCROLLWIN_PAGEDOWN, rolou);
        m_lista->Bind(wxEVT_MOUSEWHEEL, rolou);
        raiz->Add(m_lista, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
        auto* dica = new wxStaticText(this, wxID_ANY, wxString::FromUTF8(
            "Pode continuar usando o Studio. Se rolar a lista, ela para de acompanhar a placa que está subindo até voltar ao fim."));
        dica->SetForegroundColour(wxColour(102, 102, 119));
        dica->Wrap(FromDIP(500));
        raiz->Add(dica, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
        raiz->Add(new wxStaticLine(this), 0, wxEXPAND | wxTOP, FromDIP(14));
        auto* bts = new wxBoxSizer(wxHORIZONTAL);
        auto* esconder = new Button(this, wxString::FromUTF8("Esconder (continua enviando)"));
        esconder->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
        esconder->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Hide(); });
        bts->Add(esconder, 0, wxRIGHT, FromDIP(8));
        m_bt_parar = new Button(this, wxString::FromUTF8("Parar as que faltam"));
        m_bt_parar->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
        m_bt_parar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            parar = true;
            m_bt_parar->Enable(false);
            m_falta->SetLabel(wxString::FromUTF8("parando depois desta placa..."));
            Layout();
        });
        bts->Add(m_bt_parar, 0);
        raiz->Add(bts, 0, wxALL, FromDIP(14));
        Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& e) { if (e.CanVeto()) { Hide(); e.Veto(); } else e.Skip(); });
        SetSizerAndFit(raiz);
        wxGetApp().UpdateDlgDarkUI(this); studio_tema_vivo(this);
        CentreOnParent();
        m_total_placas = (int) nomes.size();
        contar();
    }

    // Antes de subir: o Studio ainda prepara o arquivo de cada placa
    void preparando(size_t k)
    {
        situacao(k, "preparando o arquivo", wxColour(240, 122, 16));
        contar();
        Update();
    }
    void tamanho(size_t k, size_t bytes)
    {
        if (k >= m_bytes.size()) m_bytes.resize(k + 1, 0);
        m_bytes[k] = bytes;
        situacao(k, "na vez", wxColour(136, 136, 153));
    }
    void subindo(size_t k, size_t agora, size_t total)
    {
        if (k >= m_linhas.size()) return;
        if (!m_inicio_ms) m_inicio_ms = ms();
        if (total) { if (k >= m_bytes.size()) m_bytes.resize(k + 1, 0); m_bytes[k] = total; }
        m_atual = agora;
        m_k = k;
        auto& l = m_linhas[k];
        if (!l.barra->IsShown()) { l.barra->Show(); l.painel->Layout(); }
        const int pct = total ? (int) (agora * 100 / total) : 0;
        l.barra->SetValue(total ? (int) (agora * 1000 / total) : 0);
        situacao(k, "enviando " + std::to_string(pct) + "%", wxColour(240, 122, 16));
        contar();
    }
    void feita(size_t k)
    {
        if (k >= m_linhas.size()) return;
        m_feitas = (int) k + 1;
        m_enviados_antes += k < m_bytes.size() ? m_bytes[k] : 0;
        m_atual = 0;
        m_linhas[k].barra->Hide();
        situacao(k, "✓ no pedido", wxColour(47, 138, 69));
        contar();
    }
    void falhou(size_t k)
    {
        if (k < m_linhas.size()) { m_linhas[k].barra->Hide(); situacao(k, "não foi", wxColour(179, 51, 51)); }
    }

private:
    struct Linha { wxPanel* painel; wxGauge* barra; wxStaticText* situacao; };
    std::vector<Linha> m_linhas;
    std::vector<size_t> m_bytes;
    wxStaticText* m_conta{nullptr};
    wxStaticText* m_falta{nullptr};
    wxGauge* m_geral{nullptr};
    wxScrolledWindow* m_lista{nullptr};
    Button* m_bt_parar{nullptr};
    bool m_seguir{true};
    int m_total_placas{0}, m_feitas{0};
    size_t m_k{0}, m_atual{0}, m_enviados_antes{0};
    long long m_inicio_ms{0};

    static long long ms() { return (long long) std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    static std::string mb(size_t b) { char t[32]; snprintf(t, sizeof(t), "%.0f MB", b / 1048576.0); return t; }

    void situacao(size_t k, const std::string& s, const wxColour& c)
    {
        if (k >= m_linhas.size()) return;
        m_linhas[k].situacao->SetLabel(wxString::FromUTF8(s));
        m_linhas[k].situacao->SetForegroundColour(c);
        m_linhas[k].painel->Layout();
        if (m_seguir) {   // mostra a linha que mudou, com uma de folga em cima
            int ppu = 1;
            m_lista->GetScrollPixelsPerUnit(nullptr, &ppu);
            const int y = m_linhas[k].painel->GetPosition().y + m_lista->GetViewStart().y * ppu;
            const int alvo = std::max(0, y - m_linhas[k].painel->GetSize().y);
            m_lista->Scroll(-1, alvo / std::max(1, ppu));
        }
    }
    void contar()
    {
        size_t total = 0;
        for (size_t b : m_bytes) total += b;
        const size_t enviado = m_enviados_antes + m_atual;
        m_conta->SetLabel(wxString::FromUTF8(std::to_string(m_feitas) + " de " + std::to_string(m_total_placas) + " placas"));
        std::string f;
        if (total && enviado) {
            f = mb(enviado) + " de " + mb(total);
            const long long passou = m_inicio_ms ? ms() - m_inicio_ms : 0;
            if (passou > 3000 && enviado > 0) {
                const double resta_s = (double) (total - std::min(total, enviado)) * passou / enviado / 1000.0;
                f += resta_s < 60 ? " - falta menos de 1 min" : " - falta cerca de " + std::to_string((int) (resta_s / 60 + 0.5)) + " min";
            }
        }
        if (!parar) m_falta->SetLabel(wxString::FromUTF8(f));
        const double frac = total ? (double) enviado / total : (m_total_placas ? (double) m_feitas / m_total_placas : 0);
        m_geral->SetValue((int) std::min(1000.0, frac * 1000));
        Layout();
    }
};

} // namespace

// 1.12.16: a última escolha de "Onde imprimir" nesta sessão (a janela reabre depois de fatiar as placas que faltam)
static int s_ultimo_onde = -1;

void StudioImprimirDialog::abrir(Plater* plater, bool todas)
{
    if (!plater) return;
    StudioImprimirDialog dlg(plater, todas);
    dlg.ShowModal();
}

// 1.12.27 (Hugo, 29/12/2026): o nome do envio é o do projeto mais o nome da placa; placa sem nome fica projeto_plate_N
static std::string nome_da_placa_do_envio(Plater* plater, const std::string& projeto, int idx)
{
    PartPlate* pl = plater ? plater->get_partplate_list().get_plate(idx) : nullptr;
    return StudioMochilaPanel::nome_do_envio(projeto, pl ? pl->get_plate_name() : std::string(), idx + 1);
}

StudioImprimirDialog::StudioImprimirDialog(Plater* plater, bool todas)
    : DPIDialog(static_cast<wxWindow*>(wxGetApp().mainframe), wxID_ANY, tx("Imprimir como Mochileiro"), wxDefaultPosition,
                wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
    , m_plater(plater)
{
    SetBackgroundColour(*wxWHITE);
    PartPlate* placa = plater->get_partplate_list().get_curr_plate();
    m_placa   = plater->get_partplate_list().get_curr_plate_index() + 1;
    // 1.12.15: as placas do projeto que têm peça
    for (int idx : StudioOrdemDialog::placas_com_peca(plater)) {
        PartPlate* pl = plater->get_partplate_list().get_plate(idx);
        const bool pronta = pl && pl->is_slice_result_ready_for_print();
        int t = 0;
        double g = 0;
        if (pronta && pl->get_slice_result()) t = (int) pl->get_slice_result()->print_statistics.modes[0].time;
        if (pronta && pl->fff_print()) g = pl->fff_print()->print_statistics().total_weight;
        m_placas_idx.push_back(idx);
        m_tempo_placa.push_back(t);
        m_gramas_placa.push_back(g);
        m_fatiada.push_back(pronta);
    }
    if (placa == nullptr || placa->empty()) {   // na vista "Todas as Placas" a placa atual pode estar vazia
        todas = true;
        if (!m_placas_idx.empty()) {
            placa   = plater->get_partplate_list().get_plate(m_placas_idx.front());
            m_placa = m_placas_idx.front() + 1;
        }
    }
    m_todas = todas && m_placas_idx.size() > 1;
    m_projeto = into_u8(plater->get_project_name());
    if (m_projeto.empty()) m_projeto = "placa";

    const int b = FromDIP(20);
    auto* raiz = new wxBoxSizer(wxVERTICAL);

    // 1.12.18 (Hugo, 22/12/2026: "tem que ter uma barra de rolagem, senão não aparecem os botões"): com 21 placas
    // e 18 cores a janela passava da altura da tela. O meio rola; o aviso e os botões ficam sempre embaixo.
    m_rolo = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
    m_rolo->SetScrollRate(0, FromDIP(12));
    // Cabeçalho no molde do Imprimir placa: miniatura, nome, tempo e gramas
    auto* topo = new wxBoxSizer(wxHORIZONTAL);
    topo->Add(new wxStaticBitmap(m_rolo, wxID_ANY, miniatura(placa, FromDIP(170))), 0, wxRIGHT, FromDIP(22));
    auto* dir = new wxBoxSizer(wxVERTICAL);
    m_nome = new wxStaticText(m_rolo, wxID_ANY, tx(nome_da_placa_do_envio(plater, m_projeto, m_placa - 1)));
    m_nome->SetFont(Label::Head_16);
    dir->Add(m_nome, 0, wxBOTTOM, FromDIP(8));
    std::string tempo;
    if (placa && placa->get_slice_result()) {
        m_tempo_s = (int) placa->get_slice_result()->print_statistics.modes[0].time;
        tempo = short_time(get_time_dhms(placa->get_slice_result()->print_statistics.modes[0].time));
    }
    m_gramas = plater->get_partplate_list().get_current_fff_print().print_statistics().total_weight;
    char peso[64];
    snprintf(peso, sizeof(peso), "%.2f g", m_gramas);
    m_resumo = new wxStaticText(m_rolo, wxID_ANY, tx("Tempo: " + tempo + "     Filamento: " + peso));
    m_resumo->SetForegroundColour(CINZA);
    dir->Add(m_resumo, 0, wxBOTTOM, FromDIP(14));

    // 1.12.15: Placas: Esta placa | Todas, com a lista das placas para desmarcar a que fica para depois
    if (m_placas_idx.size() > 1) {
        auto* r_pl = new wxStaticText(m_rolo, wxID_ANY, tx("Placas"));
        r_pl->SetFont(r_pl->GetFont().Bold());
        dir->Add(r_pl, 0, wxBOTTOM, FromDIP(4));
        auto* segp = new wxBoxSizer(wxHORIZONTAL);
        m_bt_esta  = new Button(m_rolo, tx("Esta placa (" + std::to_string(m_placa) + ")"));
        m_bt_todas = new Button(m_rolo, tx("Todas (" + std::to_string(m_placas_idx.size()) + ")"));
        m_bt_esta->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { trocar_placas(false); });
        m_bt_todas->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { trocar_placas(true); });
        segp->Add(m_bt_esta, 0, wxRIGHT, FromDIP(6));
        segp->Add(m_bt_todas, 0);
        dir->Add(segp, 0, wxBOTTOM, FromDIP(8));
        m_placas = new wxCheckListBox(m_rolo, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(420), FromDIP(22) * std::min<int>(6, m_placas_idx.size()) + FromDIP(6)));
        for (size_t k = 0; k < m_placas_idx.size(); ++k) {
            std::string l = "Placa " + std::to_string(m_placas_idx[k] + 1);
            if (m_fatiada[k]) {
                char g[48];
                snprintf(g, sizeof(g), " - %.0f g", m_gramas_placa[k]);
                l += " - " + short_time(get_time_dhms(float(m_tempo_placa[k]))) + (m_gramas_placa[k] > 0 ? g : "");
            } else
                l += " - ainda não fatiada";
            m_placas->Append(tx(l));
            m_placas->Check((unsigned) k, true);
        }
        m_placas->Bind(wxEVT_CHECKLISTBOX, [this](wxCommandEvent&) { atualizar(); });
        dir->Add(m_placas, 0, wxEXPAND | wxBOTTOM, FromDIP(14));
    }

    auto* onde = new wxStaticText(m_rolo, wxID_ANY, tx("Onde imprimir"));
    onde->SetForegroundColour(CINZA);
    dir->Add(onde, 0, wxBOTTOM, FromDIP(6));
    auto* seg = new wxBoxSizer(wxHORIZONTAL);
    m_bt_portal  = new Button(m_rolo, tx("Minha Fábrica na Plataforma"));
    m_bt_local   = new Button(m_rolo, tx("Este computador"));
    m_bt_mochila = new Button(m_rolo, tx("Imprimir na Mochila de Nerd"));
    m_bt_portal->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { trocar_onde(0); });
    m_bt_local->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { trocar_onde(1); });
    m_bt_mochila->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { trocar_onde(2); });
    seg->Add(m_bt_portal, 0, wxRIGHT, FromDIP(6));
    seg->Add(m_bt_local, 0, wxRIGHT, FromDIP(6));
    seg->Add(m_bt_mochila, 0);
    dir->Add(seg, 0, wxBOTTOM, FromDIP(14));

    auto* r_imp = new wxStaticText(m_rolo, wxID_ANY, tx("Impressora"));
    r_imp->SetForegroundColour(CINZA);
    m_r_imp = r_imp;
    dir->Add(r_imp, 0, wxBOTTOM, FromDIP(4));
    m_imp = new StudioEscolha(m_rolo, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(420), -1));
    dir->Add(m_imp, 0, wxEXPAND | wxBOTTOM, FromDIP(12));

    auto* r_como = new wxStaticText(m_rolo, wxID_ANY, tx("Como vai"));
    r_como->SetForegroundColour(CINZA);
    m_r_como = r_como;
    dir->Add(r_como, 0, wxBOTTOM, FromDIP(4));
    m_como = new StudioEscolha(m_rolo, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(420), -1));
    m_como->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { atualizar(); });
    dir->Add(m_como, 0, wxEXPAND | wxBOTTOM, FromDIP(12));

    // 1.12.16: Imprimir na Mochila de Nerd - a cor de cada filamento do arquivo (a Mochila escolhe o rolo) e um recado
    m_dir      = dir;
    m_caixa_mn = new wxBoxSizer(wxVERTICAL);
    auto* r_cores = new wxStaticText(m_rolo, wxID_ANY, tx("Cores"));
    r_cores->SetForegroundColour(CINZA);
    m_caixa_mn->Add(r_cores, 0, wxBOTTOM, FromDIP(4));
    m_mn_grade = new wxFlexGridSizer(2, FromDIP(6), FromDIP(10));
    m_mn_grade->AddGrowableCol(1);
    {
        std::vector<int> exts;
        PartPlateList& pl = plater->get_partplate_list();
        std::vector<int> quais = m_todas ? m_placas_idx : std::vector<int>{m_placa - 1};
        for (int idx : quais)
            if (PartPlate* pp = pl.get_plate(idx)) {
                // 1.12.20: o que o fatiamento usou de fato; o get_extruders dava o filamento do objeto, que podia não ser
                // o impresso (pedido 1384: "Cor 17" vermelha em todas as placas, e o arquivo era amarelo, azul...)
                std::vector<int> usados = pp->get_used_filaments();
                if (usados.empty()) usados = pp->get_extruders();
                for (int e : usados)
                    if (std::find(exts.begin(), exts.end(), e) == exts.end()) exts.push_back(e);
            }
        std::sort(exts.begin(), exts.end());
        PresetBundle* pb = wxGetApp().preset_bundle;
        for (int e : exts) {
            std::string hex, tipo;
            if (pb) {
                if (auto* c = pb->project_config.option<ConfigOptionStrings>("filament_colour"))
                    if (e - 1 >= 0 && e - 1 < (int) c->values.size()) hex = c->values[e - 1];
                if (e - 1 >= 0 && e - 1 < (int) pb->filament_presets.size())
                    if (const Preset* fp = pb->filaments.find_preset(pb->filament_presets[e - 1], false))
                        if (auto* t = fp->config.option<ConfigOptionStrings>("filament_type")) tipo = t->get_at(0);
            }
            const std::string rot = "Cor " + std::to_string(e) + (tipo.empty() ? "" : " - " + tipo) + (hex.empty() ? "" : " " + hex);
            m_mn_fil.push_back(rot);
            m_mn_ext.push_back(e);
            auto* r = new wxStaticText(m_rolo, wxID_ANY, tx(rot));
            if (hex.size() == 7 && hex[0] == '#') {
                wxColour cc(tx(hex));
                if (cc.IsOk()) {
                    r->SetBackgroundColour(cc);
                    r->SetForegroundColour((cc.Red() * 299 + cc.Green() * 587 + cc.Blue() * 114) / 1000 > 140 ? *wxBLACK : *wxWHITE);
                }
            }
            m_mn_grade->Add(r, 0, wxALIGN_CENTER_VERTICAL);
            auto* ch = new StudioEscolha(m_rolo, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(260), -1));
            ch->Append(tx("Como no arquivo"));
            ch->SetSelection(0);
            m_mn_escolhas.push_back(ch);
            m_mn_grade->Add(ch, 1, wxEXPAND);
        }
    }
    m_caixa_mn->Add(m_mn_grade, 0, wxEXPAND | wxBOTTOM, FromDIP(10));
    auto* r_rec = new wxStaticText(m_rolo, wxID_ANY, tx("Recado para a Mochila de Nerd"));
    r_rec->SetForegroundColour(CINZA);
    m_caixa_mn->Add(r_rec, 0, wxBOTTOM, FromDIP(4));
    m_mn_recado = new wxTextCtrl(m_rolo, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(420), FromDIP(48)), wxTE_MULTILINE);
    m_mn_recado->SetHint(tx("Acabamento, suporte, algo que precisa saber desta placa..."));
    m_caixa_mn->Add(m_mn_recado, 0, wxEXPAND | wxBOTTOM, FromDIP(12));
    dir->Add(m_caixa_mn, 0, wxEXPAND);

    // Quantidade e como dividir
    auto* r_qtd = new wxStaticText(m_rolo, wxID_ANY, tx("Quantidade"));
    r_qtd->SetFont(r_qtd->GetFont().Bold());
    dir->Add(r_qtd, 0, wxBOTTOM, FromDIP(4));
    auto* l_qtd = new wxBoxSizer(wxHORIZONTAL);
    m_qtd = new wxSpinCtrl(m_rolo, wxID_ANY, "1", wxDefaultPosition, wxSize(FromDIP(90), -1), wxSP_ARROW_KEYS, 1, 200, 1);
    m_qtd->SetFont(m_qtd->GetFont().Bold().Scaled(1.2f));
    l_qtd->Add(m_qtd, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    m_total = new wxStaticText(m_rolo, wxID_ANY, wxEmptyString);
    m_total->SetForegroundColour(CINZA);
    l_qtd->Add(m_total, 1, wxALIGN_CENTER_VERTICAL);
    dir->Add(l_qtd, 0, wxEXPAND | wxBOTTOM, FromDIP(10));
    m_r_dividir = new wxStaticText(m_rolo, wxID_ANY, tx("Dividir entre"));
    m_r_dividir->SetForegroundColour(CINZA);
    dir->Add(m_r_dividir, 0, wxBOTTOM, FromDIP(4));
    m_dividir = new StudioEscolha(m_rolo, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(420), -1));
    m_dividir->Append(tx("As impressoras livres (mais rápido)"));
    m_dividir->Append(tx("Uma impressora, uma depois da outra"));
    m_dividir->SetSelection(0);
    dir->Add(m_dividir, 0, wxEXPAND);
    m_qtd->Bind(wxEVT_SPINCTRL, [this](wxCommandEvent&) { atualizar(); });
    m_qtd->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { atualizar(); });
    m_dividir->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { atualizar(); });
    topo->Add(dir, 1, wxEXPAND);
    auto* corpo = new wxBoxSizer(wxVERTICAL);
    corpo->Add(topo, 0, wxEXPAND | wxALL, b);
    m_rolo->SetSizer(corpo);
    raiz->Add(m_rolo, 1, wxEXPAND);

    raiz->Add(new wxStaticLine(this), 0, wxEXPAND | wxLEFT | wxRIGHT, b);
    m_dica = new wxStaticText(this, wxID_ANY, wxEmptyString);
    m_dica->SetForegroundColour(CINZA);
    raiz->Add(m_dica, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, b);
    m_aviso = new wxStaticText(this, wxID_ANY, wxEmptyString);
    m_aviso->SetForegroundColour(LARANJA);
    raiz->Add(m_aviso, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, b / 2);

    auto* botoes = new wxBoxSizer(wxHORIZONTAL);
    botoes->AddStretchSpacer();
    m_ok = new Button(this, tx("Imprimir como Mochileiro"));
    m_ok->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
    m_ok->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { confirmar(); });
    auto* cancelar = new Button(this, _L("Cancel"));
    cancelar->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
    cancelar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
    botoes->Add(cancelar, 0, wxRIGHT, FromDIP(8));
    botoes->Add(m_ok, 0);
    raiz->Add(botoes, 0, wxEXPAND | wxALL, b);

    SetSizer(raiz);
    SetMinSize(wxSize(FromDIP(720), -1));

    montar_local();
    // Quem entrou com a conta dos Mochileiros começa no portal; sem conta, neste computador.
    NetworkAgent* agente = wxGetApp().getAgent();
    const bool entrou = agente && agente->is_user_login(ORCA_CLOUD_PROVIDER);
    m_portal = entrou;
    if (entrou) {
        wxWeakRef<StudioImprimirDialog> eu(this);
        wxGetApp().studio_opcoes_da_ordem([eu](bool ok, std::string corpo) {
            if (!eu) return;
            if (ok)
                eu->encher_portal(corpo);
            else {
                eu->m_chegou     = true;
                eu->m_erro_portal = corpo;
                eu->encher();
            }
        });
    } else {
        m_chegou      = true;
        m_erro_portal = "Entre com a conta dos Mochileiros para imprimir pelo portal.";
    }
    if (m_placas) trocar_placas(m_todas);
    trocar_onde(s_ultimo_onde >= 0 ? s_ultimo_onde : (m_portal ? 0 : 1));
    ajustar_altura();
    CentreOnParent();
    wxGetApp().UpdateDlgDarkUI(this); studio_tema_vivo(this);
}

// Cabe na tela: o meio mostra tudo quando dá; quando passa de 90% da altura, a janela para ali e o meio rola.
void StudioImprimirDialog::ajustar_altura()
{
    if (!m_rolo) { Fit(); return; }
    const wxSize dentro = m_rolo->GetSizer()->GetMinSize();
    m_rolo->SetMinSize(wxSize(dentro.x + wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, this), dentro.y));
    Fit();
    int idx = wxDisplay::GetFromWindow(this);
    if (idx == wxNOT_FOUND) idx = 0;
    const int maxh = int(wxDisplay((unsigned) idx).GetClientArea().GetHeight() * 0.9);
    if (GetSize().y > maxh) {
        m_rolo->SetMinSize(wxSize(m_rolo->GetMinSize().x, FromDIP(120)));
        SetSize(GetSize().x, maxh);
        if (GetPosition().y < 0 || GetPosition().y + maxh > wxDisplay((unsigned) idx).GetClientArea().GetBottom())
            CentreOnParent(wxVERTICAL);
    }
    Layout();
    m_rolo->FitInside();
}

void StudioImprimirDialog::on_dpi_changed(const wxRect&)
{
    ajustar_altura();
    Refresh();
}

// 1.12.13: "Bambu Lab A1", "Bambu A1" e "A1" são o mesmo modelo; "A1 mini" não.
static std::string modelo_normalizado(std::string s)
{
    std::string r;
    for (char ch : s)
        if (std::isalnum(static_cast<unsigned char>(ch))) r += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    for (const char* marca : {"bambulab", "bambu", "anycubic", "creality", "flashforge", "snapmaker", "elegoo", "prusa", "wondermaker"}) {
        const std::string m(marca);
        if (r.rfind(m, 0) == 0) { r = r.substr(m.size()); break; }
    }
    return r;
}

// Sem o modelo da impressora (outras marcas), basta a marca bater com a do arquivo.
static bool da_mesma_marca(const std::string& modelo_do_arquivo, const std::string& marca)
{
    std::string a, b;
    for (char ch : modelo_do_arquivo) if (std::isalnum(static_cast<unsigned char>(ch))) a += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    for (char ch : marca) if (std::isalnum(static_cast<unsigned char>(ch))) b += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return a.empty() || b.empty() || a.rfind(b, 0) == 0;
}

// Serve para o arquivo fatiado: o mesmo modelo (pelo código da Bambu ou pelo nome). Sem modelo conhecido, serve.
bool StudioImprimirDialog::serve(const std::string& modelo_id, const std::string& modelo_nome) const
{
    if (!m_modelo_id.empty() && !modelo_id.empty()) return modelo_id == m_modelo_id;
    if (m_modelo_nome.empty() || modelo_nome.empty()) return true;
    return modelo_normalizado(modelo_nome) == modelo_normalizado(m_modelo_nome);
}

// 1.12.16 (Hugo, 21/12/2026: todas apareciam "livre"): a situação vem do print_status da impressora (ou do
// task_status que a conta Bambu manda na lista, quando o Studio ainda não falou com ela).
static std::string situacao_local(MachineObject* obj)
{
    if (!obj->is_online()) return "desligada";
    std::string st = !obj->print_status.empty() ? obj->print_status : obj->iot_print_status;
    for (auto& ch : st) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    if (st == "RUNNING" || st == "PREPARE" || st == "SLICING" || obj->is_in_printing()) {
        const int pc = !obj->print_status.empty() ? obj->mc_print_percent : 0;
        return pc > 0 ? "imprimindo " + std::to_string(pc) + "%" : "imprimindo";
    }
    if (st == "PAUSE") return "pausada";
    if (st == "FAILED") return "com erro na última";
    if (st == "FINISH") return "livre (terminou a última)";
    return "livre";
}

// As deste computador: Bambu da conta ligada e da rede (sem as do portal) e as outras marcas.
void StudioImprimirDialog::montar_local()
{
    m_imps_local.clear();
    m_fora_local.clear();
    m_n_fora_local = 0;
    if (PresetBundle* pb = wxGetApp().preset_bundle) {
        Preset& pr    = pb->printers.get_edited_preset();
        m_modelo_id   = pr.get_printer_type(pb);
        m_modelo_nome = pr.config.has("printer_model") ? pr.config.opt_string("printer_model") : "";
        if (!m_modelo_id.empty()) {
            std::string n;
            try { n = DevPrinterConfigUtil::get_printer_display_name(m_modelo_id); } catch (...) {}
            if (!n.empty()) m_modelo_nome = n;
        }
    }
    if (DeviceManager* dev = wxGetApp().getDeviceManager()) {
        std::vector<MachineObject*> v;
        for (auto& par : dev->get_my_machine_list())
            if (par.second && !par.second->studio_do_portal && !StudioHoras::oculta(par.second->get_dev_id())) v.push_back(par.second);
        std::sort(v.begin(), v.end(), [](MachineObject* a, MachineObject* b) { return a->get_dev_name() < b->get_dev_name(); });
        for (MachineObject* obj : v) {
            std::string nome_modelo;
            try { if (!obj->printer_type.empty()) nome_modelo = DevPrinterConfigUtil::get_printer_display_name(obj->printer_type); } catch (...) {}
            if (!serve(obj->printer_type, nome_modelo.empty() ? std::string() : nome_modelo)) {
                ++m_n_fora_local;
                m_fora_local += "\n" + (obj->get_dev_name().empty() ? obj->get_dev_id() : obj->get_dev_name());
                continue;
            }
            std::string sit = situacao_local(obj);
            const std::string n = obj->get_dev_name().empty() ? obj->get_dev_id() : obj->get_dev_name();
            m_imps_local.push_back({obj->get_dev_id(), n + " - Bambu Lab" + (obj->studio_tambem_no_portal ? " (também no portal)" : "") +
                                                       " - " + sit, sit, sit.rfind("livre", 0) == 0});
        }
    }
    for (const auto& m : StudioMarcas::impressoras())
        if (!StudioHoras::oculta(m.chave) && !(m.modelo.empty() ? da_mesma_marca(m_modelo_nome, m.marca) : serve("", m.marca + " " + m.modelo))) {
            ++m_n_fora_local;
            m_fora_local += "\n" + m.nome + " (" + m.marca + (m.modelo.empty() ? "" : " " + m.modelo) + ")";
        } else if (!StudioHoras::oculta(m.chave))
            m_imps_local.push_back({m.chave, m.nome + " - " + m.marca + " - " + m.situacao, m.situacao, m.situacao == "livre"});
}

void StudioImprimirDialog::encher_portal(const std::string& corpo)
{
    m_chegou = true;
    json j;
    try { j = json::parse(corpo); } catch (...) { j = json::object(); }
    m_pode = j.is_object() && j.value("pode", false);
    m_imps_portal.clear();
    m_fora_portal.clear();
    m_n_fora_portal = 0;
    if (!m_pode) {
        m_erro_portal = texto_de(j, "texto");
        if (m_erro_portal.empty()) m_erro_portal = "Imprimir pelo portal é da Fábrica: a conta escolhida ao entrar não tem a Fila da Farm.";
    } else if (j.contains("impressoras") && j["impressoras"].is_array()) {
        for (const auto& x : j["impressoras"]) {
            if (!x.is_object()) continue;
            std::string sit = situacao_do_portal(texto_de(x, "estado"), x.value("online", false));
            if (sit == "imprimindo" && x.contains("progresso") && x["progresso"].is_number() && x["progresso"].get<int>() > 0)
                sit += " " + std::to_string(x["progresso"].get<int>()) + "%";
            const std::string modelo = texto_de(x, "modelo");
            if (StudioHoras::oculta(texto_de(x, "chave"))) continue;
            if (!serve(texto_de(x, "modelo_id"), modelo)) {
                ++m_n_fora_portal;
                m_fora_portal += "\n" + texto_de(x, "nome") + (modelo.empty() ? "" : " (" + modelo + ")");
                continue;
            }
            // 1.12.21: a mesa com a peça segura a impressora, mesmo "livre" para a Bambu
            const bool suja = texto_de(x, "mesa") == "suja";
            if (suja && (sit == "livre" || sit == "mesa com peça")) sit = "mesa com peça";
            Imp imp{texto_de(x, "chave"), texto_de(x, "nome") + (modelo.empty() ? "" : " (" + modelo + ")") + " - " + sit, sit,
                    sit == "livre"};
            imp.suja     = suja;
            imp.ultima   = texto_de(x, "ultima");
            imp.terminou = texto_de(x, "terminou_em");
            m_imps_portal.push_back(imp);
        }
        // 1.12.16 (Hugo, 21/12/2026: "tem que listar aqui como na outra aba"): de A a Z, como no Dispositivo
        std::stable_sort(m_imps_portal.begin(), m_imps_portal.end(), [](const Imp& a, const Imp& b) { return a.nome < b.nome; });
    }
    encher();
}

void StudioImprimirDialog::trocar(bool portal)
{
    trocar_onde(portal ? 0 : 1);
}

void StudioImprimirDialog::trocar_onde(int onde)
{
    s_ultimo_onde = onde;
    m_portal  = onde == 0;
    m_mochila = onde == 2;
    m_bt_portal->SetStyle(onde == 0 ? ButtonStyle::Confirm : ButtonStyle::Regular, ButtonType::Choice);
    m_bt_local->SetStyle(onde == 1 ? ButtonStyle::Confirm : ButtonStyle::Regular, ButtonType::Choice);
    m_bt_mochila->SetStyle(onde == 2 ? ButtonStyle::Confirm : ButtonStyle::Regular, ButtonType::Choice);
    if (m_mochila && !m_mn_pedido) pedir_mochila();
    encher();
}

void StudioImprimirDialog::encher()
{
    m_imp->Clear();
    m_como->Clear();
    m_dir->Show(m_caixa_mn, m_mochila, true);
    m_r_como->Show(!m_mochila);
    m_como->Show(!m_mochila);
    m_r_imp->SetLabel(tx(m_mochila ? "Pedido" : "Impressora"));
    if (m_mochila) {
        if (!m_mn_chegou)
            m_imp->Append(tx("Buscando os pedidos..."));
        else {
            m_imp->Append(tx("Começar um pedido novo"));
            for (const auto& p : m_mn_montagem) m_imp->Append(tx(p.second));
            if (!m_mn_montagem.empty()) m_imp->SetSelection(1);
        }
        if (m_imp->GetSelection() < 0) m_imp->SetSelection(0);
        m_imp->SetToolTip(tx("O pedido fica em montagem: dá para juntar mais placas antes de enviar para orçamento."));
        m_como->Append(tx("-"));
        m_como->SetSelection(0);
        atualizar();
        return;
    }
    if (m_portal) {
        if (!m_chegou)
            m_imp->Append(tx("Buscando as impressoras do portal..."));
        else if (m_imps_portal.empty())
            m_imp->Append(tx(!m_pode ? "Sem o portal agora."
                             : m_n_fora_portal ? "Nenhuma impressora " + m_modelo_nome + " na Fila da Farm."
                                               : "Nenhuma impressora na Fila da Farm."));
        else
            for (const Imp& i : m_imps_portal) m_imp->Append(tx(i.nome));
        m_como->Append(tx("Imprimir agora nesta impressora"));
        m_como->Append(tx("Imprimir agora na primeira livre"));
        m_como->Append(tx("Nova ordem de serviço..."));
        m_como->Append(tx("Juntar a uma ordem aberta..."));
    } else {
        if (m_imps_local.empty())
            m_imp->Append(tx(m_n_fora_local ? "Nenhuma impressora " + m_modelo_nome + " deste computador."
                                            : "Nenhuma impressora deste computador ligada."));
        else
            for (const Imp& i : m_imps_local) m_imp->Append(tx(i.nome));
        m_como->Append(tx("Mandar agora"));
        m_como->Append(tx("Pôr na fila deste computador"));
    }
    m_imp->SetSelection(0);
    m_como->SetSelection(0);
    // 1.12.13: as que ficaram de fora por serem de outro modelo aparecem ao parar o mouse na lista
    const int         n_fora = m_portal ? m_n_fora_portal : m_n_fora_local;
    const std::string fora   = m_portal ? m_fora_portal : m_fora_local;
    m_imp->SetToolTip(n_fora ? tx("Só as " + m_modelo_nome + ", o modelo deste arquivo. " + std::to_string(n_fora) +
                                  " não servem:" + fora)
                             : tx("Impressoras " + m_modelo_nome));
    atualizar();
}

void StudioImprimirDialog::atualizar()
{
    if (m_mochila) {
        atualizar_mochila();
        return;
    }
    m_imp->Enable(true);
    const int como = m_como->GetSelection();
    std::string dica, aviso;
    bool pode = !m_enviando;
    // 1.12.15: com Todas, o tempo e as gramas são a soma das placas marcadas, e cada placa vira uma mesa
    const std::vector<int> marcadas = placas_marcadas();
    const int n_placas = m_todas ? (int) marcadas.size() : 1;
    int    t_base = m_tempo_s;
    double g_base = m_gramas;
    if (m_todas) {
        t_base = 0;
        g_base = 0;
        for (size_t k = 0; k < m_placas_idx.size(); ++k)
            if (std::find(marcadas.begin(), marcadas.end(), m_placas_idx[k]) != marcadas.end()) {
                t_base += m_tempo_placa[k];
                g_base += m_gramas_placa[k];
            }
    }
    if (m_portal) {
        if (!m_chegou) pode = false;
        if (m_chegou && !m_pode) { aviso = m_erro_portal; pode = false; }
        const bool precisa_imp = como == 0;
        m_imp->Enable(m_pode && precisa_imp && !m_imps_portal.empty());
        if (precisa_imp && m_imps_portal.empty()) pode = false;
        dica = como == 0 ? "Vira uma ordem avulsa no topo da Fila da Farm para esta impressora: a Farm confere se a mesa está limpa "
                           "e escolhe a bandeja da AMS pela cor."
             : como == 1 ? "Vira uma ordem avulsa no topo da Fila da Farm e vai para a primeira impressora livre com a cor."
             : como == 2 ? "Abre a Nova ordem de serviço: cliente, cópias, grupo de impressoras e como sai."
                         : "Escolhe uma ordem aberta da Fila da Farm e põe esta placa nela.";
    } else {
        const bool precisa_imp = como == 0;
        m_imp->Enable(precisa_imp && !m_imps_local.empty());
        if (precisa_imp && m_imps_local.empty()) {
            pode  = false;
            aviso = "Ligue uma conta ou impressora em Mochila de Nerd 3D > Conexões.";
        }
        dica = como == 0 ? "Manda o arquivo já fatiado direto para a impressora, sem outra janela: cada cor vai para o slot da AMS de "
                           "mesmo material e cor mais perto (dá para mandar de novo pela fila, escolhendo os slots)."
                         : "Guarda a placa fatiada neste computador para mandar depois, pela aba Mochila de Nerd 3D.";
    }
    // Quantidade: o total e o "dividir entre" (só faz sentido com mais de uma e mandando agora)
    const int qtd = m_qtd ? std::max(1, m_qtd->GetValue()) : 1;
    const int pecas = qtd * n_placas;
    const bool agora = m_portal ? (como == 0 || como == 1) : como == 0;
    const bool mostra_dividir = pecas > 1 && agora && !(m_portal && como == 1);
    m_r_dividir->Show(mostra_dividir);
    m_dividir->Show(mostra_dividir);
    m_qtd->Enable(!(m_portal && (como == 2 || como == 3)));
    if (m_portal && (como == 2 || como == 3))
        m_total->SetLabel(tx("As cópias se escolhem na janela da ordem."));
    else {
        std::string t = m_todas ? std::to_string(n_placas) + " placas" + (qtd > 1 ? " x " + std::to_string(qtd) + " = " + std::to_string(pecas) + " mesas" : "")
                                : std::to_string(qtd) + (qtd == 1 ? " peça" : " peças");
        if (t_base > 0) t += " - " + short_time(get_time_dhms(float(t_base) * qtd)) + " no total";
        if (g_base > 0) {
            char g[48];
            snprintf(g, sizeof(g), " - %.0f g", g_base * qtd);
            t += g;
        }
        if (pecas > 1) t += "\nVão juntas, num grupo só na fila";
        m_total->SetLabel(tx(t));
    }
    if (m_todas) {
        if (m_portal && como == 2) m_total->SetLabel(tx("As placas e as cópias se escolhem na janela da Nova ordem."));
    }
    if (pecas > 1 && agora) {
        const bool livres = !mostra_dividir || m_dividir->GetSelection() == 0;
        if (m_portal)
            dica = livres ? "Vira uma ordem só no topo da Fila da Farm com " + std::to_string(pecas) + " mesas: a Farm divide entre as "
                            "impressoras livres com a cor e confere a mesa limpa antes de cada uma."
                          : "Vira uma ordem só no topo da Fila da Farm com " + std::to_string(pecas) + " mesas, todas nesta impressora, "
                            "uma depois da outra (a Farm espera a mesa limpa entre elas).";
        else
            dica = livres ? "A primeira vai para a impressora escolhida e as outras para as livres do mesmo modelo deste computador; "
                            "o que sobrar fica na fila, agrupado."
                          : "A primeira vai para a impressora escolhida; as outras ficam na fila, agrupadas, e você manda a próxima "
                            "quando ela terminar e a peça sair da mesa.";
    }
    // 1.12.15: as travas das várias placas
    if (m_todas) {
        if (marcadas.empty()) {
            pode  = false;
            aviso = "Marque ao menos uma placa.";
        } else if (m_portal && como == 3) {
            pode  = false;
            aviso = "Juntar a uma ordem leva uma placa só: escolha Esta placa.";
        } else if (faltam_fatiar())
            dica = "Algumas placas ainda não foram fatiadas: o Studio fatia todas e abre esta janela de novo, com Todas.";
    }
    m_ok->SetLabel(tx(m_todas && !marcadas.empty() && faltam_fatiar() && !(m_portal && como == 2) ? "Fatiar as placas que faltam"
                      : m_todas && pecas > 1 && agora ? "Imprimir " + std::to_string(pecas) + " mesas"
                      : m_enviando ? "Mandando..." : "Imprimir como Mochileiro"));
    m_dica->SetLabel(tx(dica));
    m_dica->Wrap(FromDIP(660));
    m_aviso->SetLabel(tx(aviso));
    m_aviso->Wrap(FromDIP(660));
    m_ok->Enable(pode);
    m_ok->SetStyle(pode ? ButtonStyle::Confirm : ButtonStyle::Disabled, ButtonType::Choice);
    Layout();
    ajustar_altura();
}

std::vector<int> StudioImprimirDialog::placas_marcadas() const
{
    std::vector<int> v;
    if (!m_todas || !m_placas) {
        v.push_back(m_placa - 1);
        return v;
    }
    for (unsigned k = 0; k < m_placas->GetCount() && k < m_placas_idx.size(); ++k)
        if (m_placas->IsChecked(k)) v.push_back(m_placas_idx[k]);
    return v;
}

bool StudioImprimirDialog::faltam_fatiar() const
{
    const std::vector<int> v = placas_marcadas();
    for (size_t k = 0; k < m_placas_idx.size(); ++k)
        if (!m_fatiada[k] && std::find(v.begin(), v.end(), m_placas_idx[k]) != v.end()) return true;
    return false;
}

void StudioImprimirDialog::trocar_placas(bool todas)
{
    m_todas = todas && m_placas_idx.size() > 1;
    if (m_bt_esta) m_bt_esta->SetStyle(m_todas ? ButtonStyle::Regular : ButtonStyle::Confirm, ButtonType::Choice);
    if (m_bt_todas) m_bt_todas->SetStyle(m_todas ? ButtonStyle::Confirm : ButtonStyle::Regular, ButtonType::Choice);
    if (m_placas) m_placas->Show(m_todas);
    m_nome->SetLabel(tx(m_todas ? m_projeto + " - " + std::to_string(m_placas_idx.size()) + " placas"
                                : nome_da_placa_do_envio(m_plater, m_projeto, m_placa - 1)));
    if (m_todas) {
        int t = 0;
        double g = 0;
        for (size_t k = 0; k < m_placas_idx.size(); ++k) { t += m_tempo_placa[k]; g += m_gramas_placa[k]; }
        char peso[64];
        snprintf(peso, sizeof(peso), "%.2f g", g);
        m_resumo->SetLabel(tx("Tempo: " + short_time(get_time_dhms(float(t))) + "     Filamento: " + peso + "  (as placas fatiadas)"));
    } else {
        char peso[64];
        snprintf(peso, sizeof(peso), "%.2f g", m_gramas);
        m_resumo->SetLabel(tx("Tempo: " + short_time(get_time_dhms(float(m_tempo_s))) + "     Filamento: " + peso));
    }
    atualizar();
}

void StudioImprimirDialog::confirmar()
{
    if (m_mochila) {
        confirmar_mochila();
        return;
    }
    const int como = m_como->GetSelection();
    const int i    = m_imp->GetSelection();
    const int qtd  = m_qtd ? std::max(1, m_qtd->GetValue()) : 1;
    const std::vector<int> marcadas = placas_marcadas();
    const int pecas = qtd * (m_todas ? (int) marcadas.size() : 1);
    const bool dividir = pecas > 1 && m_dividir->IsShown() && m_dividir->GetSelection() == 0;
    Plater* plater = m_plater;
    // 1.12.21 (Hugo, 23/12/2026): Imprimir agora nesta impressora com a mesa ainda com a peça: pergunta e limpa aqui
    if (m_portal && como == 0 && !dividir && i >= 0 && i < (int) m_imps_portal.size() && m_imps_portal[i].suja &&
        m_mesa_limpa_de != m_imps_portal[i].chave) {
        const Imp imp = m_imps_portal[i];
        const int r = perguntar_mesa_limpa(this, imp.nome.substr(0, imp.nome.find(" - ")), imp.ultima, imp.terminou,
                                           (m_todas ? m_projeto : nome_da_placa_do_envio(m_plater, m_projeto, m_placa - 1)), true);
        if (r != 1) return;
        m_enviando = true;
        m_ok->SetLabel(tx("Limpando a mesa..."));
        atualizar();
        wxWeakRef<StudioImprimirDialog> eu(this);
        const std::string chave = imp.chave;
        wxGetApp().studio_mesa_limpa(chave, [eu, chave](bool ok, std::string msg) {
            if (!eu) return;
            eu->m_enviando = false;
            eu->m_ok->SetLabel(tx("Imprimir como Mochileiro"));
            if (!ok) {
                eu->atualizar();
                MessageDialog dlg(eu, tx(msg), tx("Mesa limpa"), wxOK | wxICON_ERROR);
                dlg.ShowModal();
                return;
            }
            eu->m_mesa_limpa_de = chave;
            eu->confirmar();
        });
        return;
    }
    // 1.12.15: Todas as placas
    if (m_todas) {
        if (m_portal && como == 2) {   // a Nova ordem já sabe levar várias placas
            EndModal(wxID_OK);
            wxGetApp().CallAfter([plater]() {
                if (StudioOrdemDialog::todas_fatiadas(plater))
                    StudioOrdemDialog::abrir(plater, StudioOrdemDialog::Nova, true);
                else if (wxGetApp().mainframe)
                    wxGetApp().mainframe->studio_fatiar_tudo_e_abrir();
            });
            return;
        }
        if (faltam_fatiar()) {   // fatia o projeto todo e volta aqui, com Todas
            EndModal(wxID_CANCEL);
            wxGetApp().CallAfter([]() { if (wxGetApp().mainframe) wxGetApp().mainframe->studio_fatiar_tudo_e_abrir(4); });
            return;
        }
        if (!m_portal) {
            std::string chave;
            if (como == 0 && i >= 0 && i < (int) m_imps_local.size()) chave = m_imps_local[i].chave;
            EndModal(wxID_OK);
            wxGetApp().CallAfter([plater, como, chave, qtd, dividir, marcadas]() {
                std::vector<std::string> ids;
                if (!StudioMochilaPanel::por_placas_na_fila(plater, marcadas, qtd, &ids, como == 0) || ids.empty() || como != 0) return;
                const std::string r = StudioMochilaPanel::mandar_varias_aqui(ids, chave, dividir);
                if (!r.empty()) {
                    MessageDialog dlg(wxGetApp().mainframe, tx(r), tx("Imprimir como Mochileiro"), wxOK | wxICON_INFORMATION);
                    dlg.ShowModal();
                }
            });
            return;
        }
        // Portal, Imprimir agora: o projeto todo fatiado vai numa ordem só; cada placa marcada vira uma mesa
        std::string alvo = "qualquer", serie;
        if (como == 0 && i >= 0 && i < (int) m_imps_portal.size() && !dividir) {
            alvo  = "estas";
            serie = m_imps_portal[i].chave;
        }
        std::vector<std::string> ids;
        if (!StudioMochilaPanel::por_placas_na_fila(plater, marcadas, qtd, &ids, true) || ids.empty()) return;
        if (plater->send_gcode(PLATE_ALL_IDX) < 0) {
            MessageDialog dlg(this, _L("Abnormal print file data. Please slice again"), tx("Imprimir como Mochileiro"), wxOK | wxICON_ERROR);
            dlg.ShowModal();
            return;
        }
        PrintPrepareData dados;
        plater->get_print_job_data(&dados);
        // O projeto todo fica guardado junto da fila enquanto sobe (o arquivo temporário do Orca muda no próximo envio)
        const std::string todas_3mf = (fs::path(StudioMochilaPanel::pasta()) / (ids.front() + "-todas.gcode.3mf")).string();
        boost::system::error_code ec;
        fs::copy_file(dados._3mf_path, fs::path(todas_3mf), fs::copy_options::overwrite_existing, ec);
        if (ec) {
            MessageDialog dlg(this, tx("Não deu para preparar o arquivo das placas: " + ec.message()), tx("Imprimir como Mochileiro"),
                              wxOK | wxICON_ERROR);
            dlg.ShowModal();
            return;
        }
        std::string fora;
        for (int idx : m_placas_idx)
            if (std::find(marcadas.begin(), marcadas.end(), idx) == marcadas.end())
                fora += (fora.empty() ? "" : ",") + std::to_string(idx + 1);
        m_enviando = true;
        atualizar();
        m_ok->SetLabel(tx("Mandando..."));
        wxWeakRef<StudioImprimirDialog> eu(this);
        StudioMochilaPanel::mandar_ao_portal(ids, alvo, serie, [eu, todas_3mf](bool ok, std::string msg) {
            boost::system::error_code ec2;
            fs::remove(fs::path(todas_3mf), ec2);
            wxWindow* pai = eu ? static_cast<wxWindow*>(eu.get()) : static_cast<wxWindow*>(wxGetApp().mainframe);
            MessageDialog dlg(pai, tx(msg + (ok ? "\n\nAcompanhe cada placa na aba Mochila de Nerd 3D > Fila deste computador." : "")),
                              tx("Imprimir como Mochileiro"), wxOK | (ok ? wxICON_INFORMATION : wxICON_ERROR));
            dlg.ShowModal();
            if (!eu) return;
            eu->m_enviando = false;
            if (ok)
                eu->EndModal(wxID_OK);
            else
                eu->atualizar();
        }, todas_3mf, fora.empty() ? std::string() : "[[" + fora + "]]");
        return;
    }
    if (m_portal && (como == 2 || como == 3)) {
        EndModal(wxID_OK);
        wxGetApp().CallAfter([plater, como]() {
            StudioOrdemDialog::abrir(plater, como == 2 ? StudioOrdemDialog::Nova : StudioOrdemDialog::Juntar);
        });
        return;
    }
    if (!m_portal) {
        std::string chave;
        if (como == 0 && i >= 0 && i < (int) m_imps_local.size()) chave = m_imps_local[i].chave;
        EndModal(wxID_OK);
        wxGetApp().CallAfter([plater, como, chave, qtd, dividir]() {
            std::vector<std::string> ids;
            std::string id;
            if (como == 1) {
                StudioMochilaPanel::por_na_fila(plater, nullptr, qtd);
                return;
            }
            // 1.12.10: manda direto, sem a segunda janela (as cores vão para a AMS mais parecida)
            if (!StudioMochilaPanel::por_na_fila(plater, &id, qtd, &ids) || ids.empty()) return;
            const std::string r = StudioMochilaPanel::mandar_varias_aqui(ids, chave, dividir);
            if (!r.empty()) {
                MessageDialog dlg(wxGetApp().mainframe, tx(r), tx("Imprimir como Mochileiro"), wxOK | wxICON_INFORMATION);
                dlg.ShowModal();
            }
        });
        return;
    }
    // Portal: Imprimir agora (nesta ou na primeira livre), com as cópias numa ordem só. A placa entra também na fila
    // deste computador, agrupada, para acompanhar cada mesa da Farm (1.12.10).
    std::string alvo = "qualquer", serie;
    if (como == 0 && i >= 0 && i < (int) m_imps_portal.size() && !dividir) {
        alvo  = "estas";
        serie = m_imps_portal[i].chave;
    }
    std::vector<std::string> ids;
    std::string id;
    if (!StudioMochilaPanel::por_na_fila(plater, &id, qtd, &ids) || ids.empty()) return;
    m_enviando = true;
    m_ok->SetLabel(tx("Mandando..."));
    atualizar();
    wxWeakRef<StudioImprimirDialog> eu(this);
    StudioMochilaPanel::mandar_ao_portal(ids, alvo, serie, [eu](bool ok, std::string msg) {
        wxWindow* pai = eu ? static_cast<wxWindow*>(eu.get()) : static_cast<wxWindow*>(wxGetApp().mainframe);
        MessageDialog dlg(pai, tx(msg + (ok ? "\n\nAcompanhe cada peça na aba Mochila de Nerd 3D > Fila deste computador." : "")),
                          tx("Imprimir como Mochileiro"), wxOK | (ok ? wxICON_INFORMATION : wxICON_ERROR));
        dlg.ShowModal();
        if (!eu) return;
        eu->m_enviando = false;
        if (ok)
            eu->EndModal(wxID_OK);
        else {
            eu->m_ok->SetLabel(tx("Imprimir como Mochileiro"));
            eu->atualizar();
        }
    });
}

// ---- 1.12.21: "A mesa ainda está com a peça" --------------------------------------------------------------------
// Modal no padrão: título, linha, conteúdo, linha, botões à esquerda com o principal primeiro.
static std::string quando_terminou(const std::string& iso)
{
    // "2026-12-23T17:20:00Z" (UTC) -> "às 14:20" no horário daqui; sem data, nada
    if (iso.size() < 16) return "";
    std::tm t{};
    t.tm_year = std::atoi(iso.substr(0, 4).c_str()) - 1900;
    t.tm_mon  = std::atoi(iso.substr(5, 2).c_str()) - 1;
    t.tm_mday = std::atoi(iso.substr(8, 2).c_str());
    t.tm_hour = std::atoi(iso.substr(11, 2).c_str());
    t.tm_min  = std::atoi(iso.substr(14, 2).c_str());
#ifdef _WIN32
    const time_t quando = _mkgmtime(&t);
#else
    const time_t quando = timegm(&t);
#endif
    if (quando <= 0) return "";
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &quando);
#else
    localtime_r(&quando, &local);
#endif
    char hora[8];
    std::strftime(hora, sizeof hora, "%H:%M", &local);
    const long min = (long) ((std::time(nullptr) - quando) / 60);
    std::string ha = min < 1 ? "agora há pouco" : min < 60 ? "há " + std::to_string(min) + " min"
                   : min < 48 * 60 ? "há " + std::to_string(min / 60) + " h" : "há " + std::to_string(min / 1440) + " dias";
    return std::string("às ") + hora + " - " + ha;
}

int StudioImprimirDialog::perguntar_mesa_limpa(wxWindow* pai, const std::string& impressora, const std::string& ultima,
                                               const std::string& terminou_em, const std::string& o_que, bool pode_limpar)
{
    // 1.12.22: janela larga (640) para nada quebrar de linha, quadro da impressora com o selo ao lado e botões do Orca
    // (o wxButton nativo do Windows não pinta o fundo: o "laranja apagado" ficava ilegível).
    wxDialog dlg(pai, wxID_ANY, tx("A mesa ainda está com a peça"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX);
    dlg.SetBackgroundColour(*wxWHITE);
    const int m = dlg.FromDIP(22);
    const int larg = dlg.FromDIP(640) - 2 * m;
    auto* raiz = new wxBoxSizer(wxVERTICAL);
    auto linha = [&]() { raiz->Add(new wxStaticLine(&dlg, wxID_ANY, wxDefaultPosition, wxSize(larg, 1)), 0, wxEXPAND | wxLEFT | wxRIGHT, m); };
    auto* titulo = new wxStaticText(&dlg, wxID_ANY, tx("A mesa ainda está com a peça"));
    wxFont f = titulo->GetFont();
    f.SetPointSize(f.GetPointSize() + 3);
    titulo->SetFont(f.Bold());
    raiz->Add(titulo, 0, wxALL, m);
    linha();

    const wxColour cinza(0x6B, 0x72, 0x80), escuro(0x22, 0x22, 0x22);
    auto* quadro = new wxPanel(&dlg);
    quadro->SetBackgroundColour(wxColour(0xFF, 0xF7, 0xEC));
    auto* q = new wxBoxSizer(wxVERTICAL);
    auto* topo = new wxBoxSizer(wxHORIZONTAL);
    auto* nome = new wxStaticText(quadro, wxID_ANY, tx(impressora));
    wxFont fn = nome->GetFont();
    fn.SetPointSize(fn.GetPointSize() + 1);
    nome->SetFont(fn.Bold());
    nome->SetForegroundColour(escuro);
    topo->Add(nome, 0, wxALIGN_CENTER_VERTICAL);
    topo->AddStretchSpacer();
    auto* selo = new wxStaticText(quadro, wxID_ANY, tx("● Mesa com peça"));
    selo->SetForegroundColour(wxColour(0x9A, 0x4A, 0x00));
    selo->SetFont(selo->GetFont().Bold());
    topo->Add(selo, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, dlg.FromDIP(12));
    q->Add(topo, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(8));
    auto* grade = new wxFlexGridSizer(2, wxSize(dlg.FromDIP(12), dlg.FromDIP(4)));
    auto par = [&](const std::string& rot, const std::string& val) {
        auto* r = new wxStaticText(quadro, wxID_ANY, tx(rot));
        r->SetForegroundColour(cinza);
        auto* v = new wxStaticText(quadro, wxID_ANY, tx(val));
        v->SetForegroundColour(escuro);
        grade->Add(r, 0);
        grade->Add(v, 0);
    };
    if (!ultima.empty()) par("Última impressão", ultima);
    const std::string quando = quando_terminou(terminou_em);
    if (!quando.empty()) par("Terminou", quando);
    q->Add(grade, 0);
    auto* qb = new wxBoxSizer(wxVERTICAL);
    qb->Add(q, 1, wxEXPAND | wxALL, dlg.FromDIP(14));
    quadro->SetSizer(qb);
    raiz->Add(quadro, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, m);

    if (!o_que.empty()) {
        auto* rot = new wxStaticText(&dlg, wxID_ANY, tx("Vai mandar em seguida"));
        rot->SetForegroundColour(cinza);
        raiz->Add(rot, 0, wxLEFT | wxRIGHT | wxTOP, m);
        auto* arq = new wxStaticText(&dlg, wxID_ANY, tx(o_que));
        arq->SetFont(arq->GetFont().Bold());
        arq->SetForegroundColour(escuro);
        raiz->Add(arq, 0, wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(2));
        raiz->GetItem(raiz->GetItemCount() - 1)->SetBorder(m);
        raiz->GetItem(raiz->GetItemCount() - 1)->SetFlag(wxLEFT | wxRIGHT);
    }

    wxCheckBox* feito = nullptr;
    wxStaticText* dica = nullptr;
    if (pode_limpar) {
        auto* texto = new wxStaticText(&dlg, wxID_ANY, tx("Tire a peça e limpe a mesa. O Studio marca a mesa limpa na Farm e manda o arquivo."));
        texto->SetForegroundColour(escuro);
        raiz->Add(texto, 0, wxLEFT | wxRIGHT | wxTOP, m);
        auto* caixa = new wxPanel(&dlg);
        caixa->SetBackgroundColour(wxColour(0xF6, 0xF7, 0xF9));
        feito = new wxCheckBox(caixa, wxID_ANY, tx("Já tirei a peça e a mesa está limpa"));
        wxFont fc = feito->GetFont();
        fc.SetPointSize(fc.GetPointSize() + 1);
        feito->SetFont(fc.Bold());
        auto* cb = new wxBoxSizer(wxVERTICAL);
        cb->Add(feito, 0, wxALL, dlg.FromDIP(10));
        caixa->SetSizer(cb);
        raiz->Add(caixa, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, m);
        dica = new wxStaticText(&dlg, wxID_ANY, tx("Marque a caixinha acima para liberar o envio."));
        dica->SetForegroundColour(wxColour(0x8A, 0x5A, 0x00));
        raiz->Add(dica, 0, wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(6));
        raiz->GetItem(raiz->GetItemCount() - 1)->SetBorder(m);
    } else {
        auto* texto = new wxStaticText(&dlg, wxID_ANY, tx("O seu perfil não pode marcar a mesa limpa. Peça a quem cuida da Farm "
                                                        "para tirar a peça e tocar em Mesa limpa na Fila da Farm."));
        texto->Wrap(larg);
        raiz->Add(texto, 0, wxLEFT | wxRIGHT | wxTOP, m);
    }
    raiz->AddSpacer(m);
    linha();

    int resposta = 0;
    const wxSize alto(-1, dlg.FromDIP(42));
    auto* botoes = new wxBoxSizer(wxHORIZONTAL);
    if (pode_limpar) {
        auto* ok = new Button(&dlg, tx("✓ Mesa limpa, mandar agora"));
        ok->SetStyle(ButtonStyle::Disabled, ButtonType::Choice);
        ok->SetMinSize(alto);
        ok->Enable(false);
        feito->Bind(wxEVT_CHECKBOX, [ok, feito, dica, &dlg](wxCommandEvent&) {
            const bool v = feito->GetValue();
            ok->SetStyle(v ? ButtonStyle::Confirm : ButtonStyle::Disabled, ButtonType::Choice);
            ok->SetMinSize(wxSize(-1, dlg.FromDIP(42)));
            ok->Enable(v);
            if (dica) dica->Show(!v);
            dlg.Layout();
            dlg.Fit();
        });
        ok->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { resposta = 1; dlg.EndModal(wxID_OK); });
        botoes->Add(ok, 0, wxRIGHT, dlg.FromDIP(10));
    }
    auto* fila = new Button(&dlg, tx("Abrir na Fila da Farm"));
    fila->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
    fila->SetMinSize(alto);
    fila->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        wxLaunchDefaultBrowser(tx(wxGetApp().studio_endereco_do_portal() + "/mochileiros/impressoras/fila-da-farm"));
        resposta = 2;
        dlg.EndModal(wxID_OK);
    });
    botoes->Add(fila, 0, wxRIGHT, dlg.FromDIP(10));
    auto* cancelar = new Button(&dlg, tx("Cancelar"));
    cancelar->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
    cancelar->SetMinSize(alto);
    cancelar->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { resposta = 0; dlg.EndModal(wxID_CANCEL); });
    botoes->Add(cancelar, 0);
    raiz->Add(botoes, 0, wxALL, m);

    raiz->SetMinSize(wxSize(dlg.FromDIP(640), -1));
    dlg.SetSizerAndFit(raiz);
    dlg.CenterOnParent();
    studio_tema_vivo(&dlg);
    dlg.ShowModal();
    return resposta;
}

// ---- 1.12.15: "Fatiando as placas que faltam" -------------------------------------------------------------------
// Não é modal: o Orca fatia em segundo plano e o temporizador do MainFrame chama fatiando() a cada meio segundo.
namespace {
struct Fatiando {
    wxDialog* dlg{nullptr};
    std::vector<int> idx;
    std::vector<wxStaticText*> sit;
    wxGauge* barra{nullptr};
};
Fatiando& o_fatiando() { static Fatiando f; return f; }
}

void StudioImprimirDialog::fatiando(Plater* plater)
{
    if (!plater || !wxGetApp().mainframe) return;
    Fatiando& f = o_fatiando();
    PartPlateList& lista = plater->get_partplate_list();
    if (!f.dlg) {
        f.idx = StudioOrdemDialog::placas_com_peca(plater);
        f.sit.clear();
        f.dlg = new wxDialog(wxGetApp().mainframe, wxID_ANY, tx("Fatiando as placas que faltam"), wxDefaultPosition, wxDefaultSize,
                             wxCAPTION | wxFRAME_FLOAT_ON_PARENT);
        f.dlg->SetBackgroundColour(*wxWHITE);
        auto* raiz = new wxBoxSizer(wxVERTICAL);
        auto* grade = new wxFlexGridSizer(2, wxSize(f.dlg->FromDIP(30), f.dlg->FromDIP(6)));
        for (int i : f.idx) {
            grade->Add(new wxStaticText(f.dlg, wxID_ANY, tx("Placa " + std::to_string(i + 1))), 0, wxALIGN_CENTER_VERTICAL);
            auto* t = new wxStaticText(f.dlg, wxID_ANY, wxEmptyString);
            t->SetFont(t->GetFont().Bold());
            grade->Add(t, 0, wxALIGN_CENTER_VERTICAL);
            f.sit.push_back(t);
        }
        raiz->Add(grade, 0, wxALL, f.dlg->FromDIP(16));
        f.barra = new wxGauge(f.dlg, wxID_ANY, 100, wxDefaultPosition, wxSize(f.dlg->FromDIP(320), f.dlg->FromDIP(8)));
        raiz->Add(f.barra, 0, wxEXPAND | wxLEFT | wxRIGHT, f.dlg->FromDIP(16));
        auto* d = new wxStaticText(f.dlg, wxID_ANY, tx("Quando terminar, a janela Imprimir como Mochileiro abre sozinha com Todas."));
        d->SetForegroundColour(CINZA);
        d->Wrap(f.dlg->FromDIP(320));
        raiz->Add(d, 0, wxALL, f.dlg->FromDIP(16));
        f.dlg->SetSizerAndFit(raiz);
        studio_tema_vivo(f.dlg);
        f.dlg->CentreOnParent();
        f.dlg->Show();
    }
    int prontas = 0;
    bool uma_fatiando = false;
    for (size_t k = 0; k < f.idx.size() && k < f.sit.size(); ++k) {
        PartPlate* pl = lista.get_plate(f.idx[k]);
        std::string t;
        wxColour c = CINZA;
        if (pl && pl->is_slice_result_ready_for_print()) { t = "fatiada"; c = wxColour(47, 138, 69); ++prontas; }
        else if (!uma_fatiando) { t = "fatiando..."; c = LARANJA; uma_fatiando = true; }
        else t = "na vez";
        if (f.sit[k]->GetLabel() != tx(t)) { f.sit[k]->SetLabel(tx(t)); f.sit[k]->SetForegroundColour(c); }
    }
    if (f.barra && !f.idx.empty()) f.barra->SetValue(prontas * 100 / (int) f.idx.size());
    f.dlg->Layout();
}

void StudioImprimirDialog::fim_do_fatiando()
{
    Fatiando& f = o_fatiando();
    if (f.dlg) f.dlg->Destroy();
    f.dlg   = nullptr;
    f.barra = nullptr;
    f.sit.clear();
    f.idx.clear();
}


// ---- 1.12.16: Imprimir na Mochila de Nerd ------------------------------------------------------------------------

void StudioImprimirDialog::pedir_mochila()
{
    m_mn_pedido = true;
    wxWeakRef<StudioImprimirDialog> eu(this);
    StudioMN::get("/api/v1/mochila/opcoes", [eu](bool ok, std::string corpo) {
        if (!eu) return;
        if (ok)
            eu->encher_mochila(corpo);
        else {
            eu->m_mn_chegou = true;
            eu->m_mn_pode   = false;
            eu->m_mn_texto  = corpo;
            if (eu->m_mochila) eu->encher();
        }
    });
}

void StudioImprimirDialog::encher_mochila(const std::string& corpo)
{
    m_mn_chegou = true;
    json j;
    try { j = json::parse(corpo); } catch (...) { j = json::object(); }
    m_mn_pode  = j.is_object() && j.value("pode", false);
    m_mn_texto = texto_de(j, "texto");
    if (!m_mn_pode && m_mn_texto.empty()) m_mn_texto = "A Mochila de Nerd não está recebendo pedidos de impressão agora.";
    m_mn_modelos.clear();
    m_mn_cores.clear();
    m_mn_montagem.clear();
    for (const auto& m : j.value("modelos", json::array()))
        if (m.is_string()) m_mn_modelos.push_back(m.get<std::string>());
    for (const auto& c : j.value("cores", json::array()))
        if (c.is_string()) m_mn_cores.push_back(c.get<std::string>());
    for (const auto& p : j.value("montagem", json::array())) {
        if (!p.is_object() || !p.contains("id")) continue;
        const int id = p["id"].is_number() ? p["id"].get<int>() : 0;
        if (!id) continue;
        const std::string n = texto_de(p, "n_itens");
        m_mn_montagem.emplace_back(id, "Pedido em montagem " + std::to_string(id) + " - " + n + (n == "1" ? " item" : " itens"));
    }
    // As cores da Mochila em cada filamento do arquivo
    for (StudioEscolha* ch : m_mn_escolhas) {
        const int sel = ch->GetSelection();
        ch->Clear();
        ch->Append(tx("Como no arquivo"));
        for (const std::string& c : m_mn_cores) ch->Append(tx(c));
        ch->SetSelection(sel >= 0 && sel < (int) ch->GetCount() ? sel : 0);
    }
    if (m_mochila) encher();
}

// O arquivo precisa estar fatiado para um modelo que a Mochila de Nerd tem na Fila da Farm.
bool StudioImprimirDialog::serve_na_mochila() const
{
    if (m_mn_modelos.empty()) return true;
    for (const std::string& m : m_mn_modelos)
        if (serve("", m)) return true;
    return false;
}

void StudioImprimirDialog::atualizar_mochila()
{
    std::string dica, aviso;
    bool pode = !m_enviando && m_mn_chegou;
    const std::vector<int> marcadas = placas_marcadas();
    const int n_placas = m_todas ? (int) marcadas.size() : 1;
    int    t_base = m_tempo_s;
    double g_base = m_gramas;
    if (m_todas) {
        t_base = 0;
        g_base = 0;
        for (size_t k = 0; k < m_placas_idx.size(); ++k)
            if (std::find(marcadas.begin(), marcadas.end(), m_placas_idx[k]) != marcadas.end()) {
                t_base += m_tempo_placa[k];
                g_base += m_gramas_placa[k];
            }
    }
    m_r_dividir->Show(false);
    m_dividir->Show(false);
    m_qtd->Enable(true);
    m_imp->Enable(m_mn_chegou && m_mn_pode);
    if (m_mn_chegou && !m_mn_pode) {
        pode  = false;
        aviso = m_mn_texto;
    } else if (m_mn_chegou && !serve_na_mochila()) {
        pode = false;
        std::string ms;
        for (const std::string& m : m_mn_modelos) ms += (ms.empty() ? "" : ", ") + m;
        aviso = "A Mochila de Nerd imprime em " + ms + ". Este arquivo foi fatiado para " +
                (m_modelo_nome.empty() ? std::string("outro modelo") : m_modelo_nome) +
                ": escolha uma dessas impressoras na Preparação e fatie de novo.";
    }
    const int qtd = m_qtd ? std::max(1, m_qtd->GetValue()) : 1;
    std::string t = m_todas ? std::to_string(n_placas) + " placas x " + std::to_string(qtd)
                            : std::to_string(qtd) + (qtd == 1 ? " peça" : " peças");
    if (t_base > 0) t += " - " + short_time(get_time_dhms(float(t_base) * qtd)) + " de impressão";
    if (g_base > 0) {
        char g[48];
        snprintf(g, sizeof(g), " - %.0f g", g_base * qtd);
        t += g;
    }
    m_total->SetLabel(tx(t));
    dica = "A Mochila de Nerd imprime nas impressoras dela. O arquivo já fatiado vai para um pedido em montagem: junte mais "
           "placas se quiser e, na aba Mochila de Nerd 3D > Pedidos na Mochila de Nerd, toque em Enviar para orçamento.";
    if (m_todas) {
        if (marcadas.empty()) {
            pode  = false;
            aviso = "Marque ao menos uma placa.";
        } else if (faltam_fatiar())
            dica = "Algumas placas ainda não foram fatiadas: o Studio fatia todas e abre esta janela de novo.";
    }
    const int sel = m_imp->GetSelection();
    const std::string onde = sel > 0 && sel - 1 < (int) m_mn_montagem.size() ? " no pedido " + std::to_string(m_mn_montagem[sel - 1].first)
                                                                             : " num pedido novo";
    m_ok->SetLabel(tx(m_enviando ? "Mandando..."
                      : m_todas && !marcadas.empty() && faltam_fatiar() ? "Fatiar as placas que faltam"
                      : m_todas ? "Pôr " + std::to_string(n_placas) + " placas" + onde
                                : "Pôr" + onde));
    m_dica->SetLabel(tx(dica));
    m_dica->Wrap(FromDIP(660));
    m_aviso->SetLabel(tx(aviso));
    m_aviso->Wrap(FromDIP(660));
    m_ok->Enable(pode);
    m_ok->SetStyle(pode ? ButtonStyle::Confirm : ButtonStyle::Disabled, ButtonType::Choice);
    Layout();
    ajustar_altura();
}

void StudioImprimirDialog::confirmar_mochila()
{
    if (m_todas && faltam_fatiar()) {   // fatia o projeto todo e volta aqui, na mesma aba
        EndModal(wxID_CANCEL);
        wxGetApp().CallAfter([]() { if (wxGetApp().mainframe) wxGetApp().mainframe->studio_fatiar_tudo_e_abrir(4); });
        return;
    }
    const std::vector<int> placas = placas_marcadas();
    const int qtd = m_qtd ? std::max(1, m_qtd->GetValue()) : 1;
    const int sel = m_imp->GetSelection();
    const std::string pedido = sel > 0 && sel - 1 < (int) m_mn_montagem.size() ? std::to_string(m_mn_montagem[sel - 1].first) : "novo";
    json cores = json::array();
    for (size_t k = 0; k < m_mn_escolhas.size() && k < m_mn_fil.size(); ++k) {
        const int c = m_mn_escolhas[k]->GetSelection();
        cores.push_back(m_mn_fil[k] + ": " + (c > 0 ? into_u8(m_mn_escolhas[k]->GetString(c)) : std::string("como no arquivo")));
    }
    const std::string recado = into_u8(m_mn_recado->GetValue());

    // Cada placa vira um .gcode.3mf próprio (o arquivo temporário do Orca muda a cada envio), guardado junto da fila
    struct Uma { std::string arquivo, nome; int placa; int tempo; double gramas; json cores; };
    auto lista = std::make_shared<std::vector<Uma>>();
    std::vector<std::string> nomes_prog;
    for (int idx : placas) nomes_prog.push_back(placas.size() > 1 ? "Placa " + std::to_string(idx + 1) : m_projeto);
    const std::string onde_prog = pedido == "novo" ? "num pedido novo" : "no pedido " + pedido;
    auto* prog = new ProgressoMN(wxGetApp().mainframe, (placas.size() > 1 ? "Pondo " + std::to_string(placas.size()) + " placas "
                                                                          : std::string("Pondo a placa ")) + onde_prog, nomes_prog);
    prog->Show();
    prog->Update();
    wxWeakRef<ProgressoMN> wp(prog);
    for (int idx : placas) {
        prog->preparando(lista->size());
        if (m_plater->send_gcode(idx) < 0) {
            prog->Destroy();
            MessageDialog dlg(this, _L("Abnormal print file data. Please slice again"), tx("Imprimir na Mochila de Nerd"), wxOK | wxICON_ERROR);
            dlg.ShowModal();
            return;
        }
        PrintPrepareData dados;
        m_plater->get_print_job_data(&dados);
        const std::string destino = (fs::path(StudioMochilaPanel::pasta()) / ("mn-" + std::to_string(idx + 1) + "-" +
                                     std::to_string((long long) std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()) + ".gcode.3mf")).string();
        boost::system::error_code ec;
        fs::copy_file(dados._3mf_path, fs::path(destino), fs::copy_options::overwrite_existing, ec);
        if (ec) {
            prog->Destroy();
            MessageDialog dlg(this, tx("Não deu para preparar o arquivo da placa: " + ec.message()), tx("Imprimir na Mochila de Nerd"),
                              wxOK | wxICON_ERROR);
            dlg.ShowModal();
            return;
        }
        int t = 0;
        double g = 0;
        for (size_t k = 0; k < m_placas_idx.size(); ++k)
            if (m_placas_idx[k] == idx) { t = m_tempo_placa[k]; g = m_gramas_placa[k]; }
        if (!m_todas) { t = m_tempo_s; g = m_gramas; }
        json cores_da_placa = json::array();
        {
            std::vector<int> usados;
            if (PartPlate* pp = m_plater->get_partplate_list().get_plate(idx)) {
                usados = pp->get_used_filaments();
                if (usados.empty()) usados = pp->get_extruders();
            }
            for (size_t k = 0; k < cores.size() && k < m_mn_ext.size(); ++k)
                if (usados.empty() || std::find(usados.begin(), usados.end(), m_mn_ext[k]) != usados.end())
                    cores_da_placa.push_back(cores[k]);
        }
        prog->tamanho(lista->size(), (size_t) fs::file_size(fs::path(destino), ec));
        lista->push_back({destino, nome_da_placa_do_envio(m_plater, m_projeto, idx), idx + 1, t, g,
                          cores_da_placa});
    }
    // 1.12.20: a janela Imprimir como Mochileiro fecha e o envio segue na janela de progresso (o Studio fica livre)
    const std::string modelo = m_modelo_nome;
    EndModal(wxID_OK);
    // Uma de cada vez: a primeira abre o pedido (ou entra no escolhido) e as outras vão para o mesmo
    auto proxima = std::make_shared<std::function<void(size_t, std::string)>>();
    auto acabar = std::make_shared<std::function<void(size_t, int, bool, std::string)>>();
    *acabar = [wp, lista, proxima, acabar](size_t feitas, int pid, bool deu, std::string msg) {
        boost::system::error_code ec;
        for (size_t r = feitas; r < lista->size(); ++r) fs::remove(fs::path((*lista)[r].arquivo), ec);
        const bool parou = wp && wp->parar && feitas < lista->size();
        if (wp) wp->Destroy();
        const size_t total = lista->size();
        // Solta a corrente (as funções guardavam a si mesmas). A conversa com quem usa vai num CallAfter próprio,
        // depois de soltar: uma janela modal aqui dentro rodaria o CallAfter e apagaria esta função no meio.
        auto p_ = proxima;
        auto a_ = acabar;
        wxGetApp().CallAfter([p_, a_, feitas, total, pid, deu, msg, parou]() {
            *p_ = nullptr;
            *a_ = nullptr;
            wxWindow* pai = wxGetApp().mainframe;
            if (!deu && !feitas) {
                MessageDialog dlg(pai, tx(msg.empty() ? "O portal não aceitou." : msg), tx("Imprimir na Mochila de Nerd"), wxOK | wxICON_ERROR);
                dlg.ShowModal();
                return;
            }
            std::string texto = msg;
            if (parou)
                texto = "Parei: " + std::to_string(feitas) + " de " + std::to_string(total) + " placas ficaram no pedido.";
            else if (!deu)
                texto = std::to_string(feitas) + " de " + std::to_string(total) + " placas ficaram no pedido. A seguinte não foi: " + msg;
            if (!pid) return;
            MessageDialog dlg(pai, tx(texto + "\n\nVer o pedido agora?"), tx("Imprimir na Mochila de Nerd"),
                              wxYES_NO | (deu || parou ? wxICON_INFORMATION : wxICON_WARNING));
            if (dlg.ShowModal() == wxID_YES)
                wxGetApp().CallAfter([pid]() { StudioMochilaPanel::abrir_pedidos(pid); });
            else
                StudioPedidosMN::avisar_que_mudou(pid);
        });
    };
    auto ultimo_pid = std::make_shared<int>(0);
    *proxima = [wp, lista, proxima, acabar, ultimo_pid, qtd, cores, recado, modelo](size_t k, std::string pedido) {
        if (k >= lista->size()) return;
        if (wp && wp->parar && k > 0) { (*acabar)(k, *ultimo_pid, true, ""); return; }
        const Uma& u = (*lista)[k];
        std::vector<std::pair<std::string, std::string>> campos = {
            {"nome", u.nome}, {"placa", std::to_string(u.placa)}, {"modelo", modelo}, {"quantidade", std::to_string(qtd)},
            {"cores", u.cores.dump()}, {"recado", recado}, {"tempo_s", std::to_string(u.tempo)}, {"pedido", pedido}};
        char g[32];
        snprintf(g, sizeof(g), "%.2f", u.gramas);
        campos.emplace_back("gramas", g);
        const std::string arquivo = u.arquivo;
        if (wp) wp->subindo(k, 0, 0);
        StudioMN::post_arquivo("/api/v1/mochila/item", arquivo, u.nome + ".gcode.3mf", campos,
                               [wp, lista, proxima, acabar, ultimo_pid, k, arquivo](bool ok, std::string corpo) {
            boost::system::error_code ec;
            fs::remove(fs::path(arquivo), ec);
            bool deu = false;
            std::string msg = corpo;
            int pid = 0;
            if (ok) {
                try {
                    auto j = json::parse(corpo);
                    deu = j.value("ok", false);
                    msg = texto_de(j, "texto");
                    pid = j.contains("pedido") && j["pedido"].is_number() ? j["pedido"].get<int>() : 0;
                } catch (...) { msg = "O portal não respondeu do jeito esperado."; }
            }
            if (!deu) {
                if (wp) wp->falhou(k);
                (*acabar)(k, *ultimo_pid, false, msg);
                return;
            }
            if (pid) *ultimo_pid = pid;
            if (wp) wp->feita(k);
            if (k + 1 < lista->size()) {
                (*proxima)(k + 1, std::to_string(*ultimo_pid));
                return;
            }
            (*acabar)(k + 1, *ultimo_pid, true, msg);
        }, [wp, k](size_t agora, size_t total) { if (wp) wp->subindo(k, agora, total); });
    };
    (*proxima)(0, pedido);
}

}} // namespace Slic3r::GUI
