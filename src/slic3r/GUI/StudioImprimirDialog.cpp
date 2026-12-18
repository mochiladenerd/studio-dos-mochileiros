#include "StudioImprimirDialog.hpp"

#include <algorithm>

#include <wx/choice.h>
#include <wx/image.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/weakref.h>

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
#include "StudioMochilaPanel.hpp"
#include "StudioOrdemDialog.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/Label.hpp"
#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Utils.hpp"
#include "libslic3r/GCode/ThumbnailData.hpp"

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
    return estado.empty() ? "ligada" : estado;
}

} // namespace

void StudioImprimirDialog::abrir(Plater* plater)
{
    if (!plater) return;
    StudioImprimirDialog dlg(plater);
    dlg.ShowModal();
}

StudioImprimirDialog::StudioImprimirDialog(Plater* plater)
    : DPIDialog(static_cast<wxWindow*>(wxGetApp().mainframe), wxID_ANY, tx("Imprimir como Mochileiro"), wxDefaultPosition,
                wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
    , m_plater(plater)
{
    SetBackgroundColour(*wxWHITE);
    PartPlate* placa = plater->get_partplate_list().get_curr_plate();
    m_placa   = plater->get_partplate_list().get_curr_plate_index() + 1;
    m_projeto = into_u8(plater->get_project_name());
    if (m_projeto.empty()) m_projeto = "placa";

    const int b = FromDIP(20);
    auto* raiz = new wxBoxSizer(wxVERTICAL);

    // Cabeçalho no molde do Imprimir placa: miniatura, nome, tempo e gramas
    auto* topo = new wxBoxSizer(wxHORIZONTAL);
    topo->Add(new wxStaticBitmap(this, wxID_ANY, miniatura(placa, FromDIP(170))), 0, wxRIGHT, FromDIP(22));
    auto* dir = new wxBoxSizer(wxVERTICAL);
    auto* nome = new wxStaticText(this, wxID_ANY, tx(m_projeto + "_plate_" + std::to_string(m_placa)));
    nome->SetFont(Label::Head_16);
    dir->Add(nome, 0, wxBOTTOM, FromDIP(8));
    std::string tempo;
    if (placa && placa->get_slice_result())
        tempo = short_time(get_time_dhms(placa->get_slice_result()->print_statistics.modes[0].time));
    char peso[64];
    snprintf(peso, sizeof(peso), "%.2f g", plater->get_partplate_list().get_current_fff_print().print_statistics().total_weight);
    auto* resumo = new wxStaticText(this, wxID_ANY, tx("Tempo: " + tempo + "     Filamento: " + peso));
    resumo->SetForegroundColour(CINZA);
    dir->Add(resumo, 0, wxBOTTOM, FromDIP(14));

    auto* onde = new wxStaticText(this, wxID_ANY, tx("Onde imprimir"));
    onde->SetForegroundColour(CINZA);
    dir->Add(onde, 0, wxBOTTOM, FromDIP(6));
    auto* seg = new wxBoxSizer(wxHORIZONTAL);
    m_bt_portal = new Button(this, tx("Portal Mochila de Nerd"));
    m_bt_local  = new Button(this, tx("Este computador"));
    m_bt_portal->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { trocar(true); });
    m_bt_local->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { trocar(false); });
    seg->Add(m_bt_portal, 0, wxRIGHT, FromDIP(6));
    seg->Add(m_bt_local, 0);
    dir->Add(seg, 0, wxBOTTOM, FromDIP(14));

    auto* r_imp = new wxStaticText(this, wxID_ANY, tx("Impressora"));
    r_imp->SetForegroundColour(CINZA);
    dir->Add(r_imp, 0, wxBOTTOM, FromDIP(4));
    m_imp = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(420), -1));
    dir->Add(m_imp, 0, wxEXPAND | wxBOTTOM, FromDIP(12));

    auto* r_como = new wxStaticText(this, wxID_ANY, tx("Como vai"));
    r_como->SetForegroundColour(CINZA);
    dir->Add(r_como, 0, wxBOTTOM, FromDIP(4));
    m_como = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(420), -1));
    m_como->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { atualizar(); });
    dir->Add(m_como, 0, wxEXPAND);
    topo->Add(dir, 1, wxEXPAND);
    raiz->Add(topo, 0, wxEXPAND | wxALL, b);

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
    trocar(m_portal);
    Fit();
    CentreOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
}

void StudioImprimirDialog::on_dpi_changed(const wxRect&)
{
    Fit();
    Refresh();
}

// As deste computador: Bambu da conta ligada e da rede (sem as do portal) e as outras marcas.
void StudioImprimirDialog::montar_local()
{
    m_imps_local.clear();
    if (DeviceManager* dev = wxGetApp().getDeviceManager()) {
        std::vector<MachineObject*> v;
        for (auto& par : dev->get_my_machine_list())
            if (par.second && !par.second->studio_do_portal) v.push_back(par.second);
        std::sort(v.begin(), v.end(), [](MachineObject* a, MachineObject* b) { return a->get_dev_name() < b->get_dev_name(); });
        for (MachineObject* obj : v) {
            std::string sit = !obj->is_online() ? "desligada" : obj->is_in_printing() ? "imprimindo" : "livre";
            const std::string n = obj->get_dev_name().empty() ? obj->get_dev_id() : obj->get_dev_name();
            m_imps_local.push_back({obj->get_dev_id(), n + " - Bambu Lab - " + sit, sit, sit == "livre"});
        }
    }
    for (const auto& m : StudioMarcas::impressoras())
        m_imps_local.push_back({m.chave, m.nome + " - " + m.marca + " - " + m.situacao, m.situacao, m.situacao == "livre"});
}

void StudioImprimirDialog::encher_portal(const std::string& corpo)
{
    m_chegou = true;
    json j;
    try { j = json::parse(corpo); } catch (...) { j = json::object(); }
    m_pode = j.is_object() && j.value("pode", false);
    m_imps_portal.clear();
    if (!m_pode) {
        m_erro_portal = texto_de(j, "texto");
        if (m_erro_portal.empty()) m_erro_portal = "Imprimir pelo portal é da Fábrica: a conta escolhida ao entrar não tem a Fila da Farm.";
    } else if (j.contains("impressoras") && j["impressoras"].is_array()) {
        for (const auto& x : j["impressoras"]) {
            if (!x.is_object()) continue;
            const std::string sit = situacao_do_portal(texto_de(x, "estado"), x.value("online", false));
            const std::string modelo = texto_de(x, "modelo");
            m_imps_portal.push_back({texto_de(x, "chave"),
                                     texto_de(x, "nome") + (modelo.empty() ? "" : " (" + modelo + ")") + " - " + sit, sit,
                                     sit == "livre"});
        }
        std::stable_sort(m_imps_portal.begin(), m_imps_portal.end(), [](const Imp& a, const Imp& b) { return a.livre && !b.livre; });
    }
    encher();
}

void StudioImprimirDialog::trocar(bool portal)
{
    m_portal = portal;
    m_bt_portal->SetStyle(portal ? ButtonStyle::Confirm : ButtonStyle::Regular, ButtonType::Choice);
    m_bt_local->SetStyle(portal ? ButtonStyle::Regular : ButtonStyle::Confirm, ButtonType::Choice);
    encher();
}

void StudioImprimirDialog::encher()
{
    m_imp->Clear();
    m_como->Clear();
    if (m_portal) {
        if (!m_chegou)
            m_imp->Append(tx("Buscando as impressoras do portal..."));
        else if (m_imps_portal.empty())
            m_imp->Append(tx(m_pode ? "Nenhuma impressora na Fila da Farm." : "Sem o portal agora."));
        else
            for (const Imp& i : m_imps_portal) m_imp->Append(tx(i.nome));
        m_como->Append(tx("Imprimir agora nesta impressora"));
        m_como->Append(tx("Imprimir agora na primeira livre"));
        m_como->Append(tx("Nova ordem de serviço..."));
        m_como->Append(tx("Juntar a uma ordem aberta..."));
    } else {
        if (m_imps_local.empty())
            m_imp->Append(tx("Nenhuma impressora deste computador ligada."));
        else
            for (const Imp& i : m_imps_local) m_imp->Append(tx(i.nome));
        m_como->Append(tx("Mandar agora (escolhe as cores no passo seguinte)"));
        m_como->Append(tx("Pôr na fila deste computador"));
    }
    m_imp->SetSelection(0);
    m_como->SetSelection(0);
    atualizar();
}

void StudioImprimirDialog::atualizar()
{
    const int como = m_como->GetSelection();
    std::string dica, aviso;
    bool pode = !m_enviando;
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
        dica = como == 0 ? "Manda o arquivo já fatiado direto para a impressora; no passo seguinte você liga cada cor a um slot."
                         : "Guarda a placa fatiada neste computador para mandar depois, pela aba Mochila de Nerd 3D.";
    }
    m_dica->SetLabel(tx(dica));
    m_dica->Wrap(FromDIP(660));
    m_aviso->SetLabel(tx(aviso));
    m_aviso->Wrap(FromDIP(660));
    m_ok->Enable(pode);
    m_ok->SetStyle(pode ? ButtonStyle::Confirm : ButtonStyle::Disabled, ButtonType::Choice);
    Layout();
    Fit();
}

void StudioImprimirDialog::confirmar()
{
    const int como = m_como->GetSelection();
    const int i    = m_imp->GetSelection();
    Plater* plater = m_plater;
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
        wxGetApp().CallAfter([plater, como, chave]() {
            if (como == 1) {
                StudioMochilaPanel::por_na_fila(plater);
                return;
            }
            std::string id;
            if (StudioMochilaPanel::por_na_fila(plater, &id) && !id.empty())
                StudioMochilaPanel::mandar_agora(id, chave);
        });
        return;
    }
    // Portal: Imprimir agora (nesta ou na primeira livre). Como no Enviar da Bambu: a placa vai num .3mf com o G-code.
    std::vector<std::pair<std::string, std::string>> campos;
    campos.emplace_back("placa", std::to_string(m_placa));
    campos.emplace_back("acao", "agora");
    if (como == 0 && i >= 0 && i < (int) m_imps_portal.size()) {
        campos.emplace_back("alvo", "estas");
        campos.emplace_back("impressora", m_imps_portal[i].chave);
    } else {
        campos.emplace_back("alvo", "qualquer");
    }
    campos.emplace_back("copias", "1");
    if (m_plater->send_gcode(m_placa - 1) < 0) {
        MessageDialog dlg(this, _L("Abnormal print file data. Please slice again"), _L("Send Failed"), wxOK | wxICON_ERROR);
        dlg.ShowModal();
        return;
    }
    PrintPrepareData dados;
    m_plater->get_print_job_data(&dados);
    m_enviando = true;
    m_ok->SetLabel(tx("Mandando..."));
    atualizar();
    wxWeakRef<StudioImprimirDialog> eu(this);
    wxGetApp().studio_mandar_ordem(dados._3mf_path.string(), m_projeto + ".3mf", campos, [eu](bool ok, std::string msg) {
        wxWindow* pai = eu ? static_cast<wxWindow*>(eu.get()) : static_cast<wxWindow*>(wxGetApp().mainframe);
        MessageDialog dlg(pai, tx(msg), tx("Imprimir como Mochileiro"), wxOK | (ok ? wxICON_INFORMATION : wxICON_ERROR));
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

}} // namespace Slic3r::GUI
