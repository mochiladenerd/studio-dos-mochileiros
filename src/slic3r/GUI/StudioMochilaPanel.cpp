#include "StudioMochilaPanel.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <functional>

#include <wx/button.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/listctrl.h>
#include <wx/sizer.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/choice.h>
#include <wx/checkbox.h>
#include <wx/timer.h>
#include <wx/utils.h>
#include <wx/weakref.h>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "Plater.hpp"
#include "PartPlate.hpp"
#include "Jobs/PrintJob.hpp"
#include "GLToolbar.hpp"
#include "DeviceManager.hpp"
#include "DeviceCore/DevManager.h"
#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Utils.hpp"
#include "slic3r/Utils/NetworkAgent.hpp"
#include "slic3r/Utils/CloudProvider.hpp"

namespace Slic3r { namespace GUI {

using json = nlohmann::json;
namespace fs = boost::filesystem;

namespace {

wxString tx(const std::string& s) { return wxString::FromUTF8(s.c_str()); }

// A aba aberta agora (há uma só); a fila chega de fora (botão Mochila de Nerd) e avisa por aqui.
wxWeakRef<StudioMochilaPanel>& aba_aberta()
{
    static wxWeakRef<StudioMochilaPanel> p;
    return p;
}

std::string agora_na_tela()
{
    std::time_t t = std::time(nullptr);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%d/%m/%Y %H:%M", std::localtime(&t));
    return buf;
}

std::string texto(const json& j, const char* k)
{
    if (!j.contains(k)) return "";
    if (j[k].is_string()) return j[k].get<std::string>();
    if (j[k].is_number_integer()) return std::to_string(j[k].get<long long>());
    return "";
}

} // namespace

// ---- A fila deste computador (arquivo) ----

std::string StudioMochilaPanel::pasta()
{
    fs::path p = fs::path(data_dir()) / "studio_fila_local";
    boost::system::error_code ec;
    fs::create_directories(p, ec);
    return p.string();
}

std::vector<StudioMochilaPanel::Item> StudioMochilaPanel::ler()
{
    std::vector<Item> v;
    try {
        boost::nowide::ifstream f((fs::path(pasta()) / "fila.json").string());
        if (!f) return v;
        json j = json::parse(f, nullptr, false);
        if (!j.is_array()) return v;
        for (const auto& x : j) {
            if (!x.is_object()) continue;
            Item it;
            it.id         = texto(x, "id");
            it.nome       = texto(x, "nome");
            it.arquivo    = texto(x, "arquivo");
            it.criado_em  = texto(x, "criado_em");
            it.mandado_em = texto(x, "mandado_em");
            it.placa      = x.value("placa", 1);
            if (!it.arquivo.empty()) v.push_back(it);
        }
    } catch (...) {}
    return v;
}

void StudioMochilaPanel::gravar(const std::vector<Item>& itens)
{
    json j = json::array();
    for (const auto& it : itens)
        j.push_back({{"id", it.id}, {"nome", it.nome}, {"arquivo", it.arquivo}, {"criado_em", it.criado_em},
                     {"mandado_em", it.mandado_em}, {"placa", it.placa}});
    try {
        const fs::path destino = fs::path(pasta()) / "fila.json";
        const fs::path tmp     = fs::path(pasta()) / "fila.json.tmp";
        {
            boost::nowide::ofstream f(tmp.string());
            f << j.dump(2);
        }
        boost::system::error_code ec;
        fs::rename(tmp, destino, ec);
        if (ec) {
            fs::copy_file(tmp, destino, fs::copy_options::overwrite_existing, ec);
            fs::remove(tmp, ec);
        }
    } catch (const std::exception& e) {
        BOOST_LOG_TRIVIAL(error) << "Studio: não gravou a fila deste computador: " << e.what();
    }
}

bool StudioMochilaPanel::por_na_fila(Plater* plater)
{
    if (!plater) return false;
    const int indice = plater->get_partplate_list().get_curr_plate_index();
    if (plater->send_gcode(indice) < 0) {
        MessageDialog dlg(wxGetApp().mainframe, _L("Abnormal print file data. Please slice again"), tx("Fila deste computador"),
                          wxOK | wxICON_ERROR);
        dlg.ShowModal();
        return false;
    }
    PrintPrepareData dados;
    plater->get_print_job_data(&dados);

    std::string projeto = into_u8(plater->get_project_name());
    if (projeto.empty()) projeto = "placa";
    const std::string id = std::to_string((long long) std::time(nullptr)) + "-" + std::to_string(indice + 1);
    std::string seguro;
    for (char c : projeto) seguro += (std::isalnum((unsigned char) c) || c == '-' || c == '_') ? c : '_';
    if (seguro.size() > 60) seguro.resize(60);
    const fs::path destino = fs::path(pasta()) / (id + "-" + seguro + ".gcode.3mf");
    boost::system::error_code ec;
    fs::copy_file(dados._3mf_path, destino, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        MessageDialog dlg(wxGetApp().mainframe, tx("Não deu para guardar a placa na fila: " + ec.message()),
                          tx("Fila deste computador"), wxOK | wxICON_ERROR);
        dlg.ShowModal();
        return false;
    }
    auto itens = ler();
    Item it;
    it.id        = id;
    it.nome      = projeto;
    it.arquivo   = destino.string();
    it.criado_em = agora_na_tela();
    it.placa     = indice + 1;
    itens.push_back(it);
    gravar(itens);
    avisar();

    int esperando = 0;
    for (const auto& x : itens)
        if (x.mandado_em.empty()) ++esperando;
    MessageDialog dlg(wxGetApp().mainframe,
                      tx("A placa " + std::to_string(indice + 1) + " de " + projeto + " entrou na fila deste computador. " +
                         "Agora são " + std::to_string(esperando) + " na fila.\n\nPara mandar, abra a aba Mochila de Nerd 3D."),
                      tx("Fila deste computador"), wxOK | wxICON_INFORMATION);
    dlg.ShowModal();
    return true;
}

void StudioMochilaPanel::avisar()
{
    if (StudioMochilaPanel* p = aba_aberta().get())
        p->CallAfter([p]() { p->atualizar(); });
}

// ---- A aba ----

wxSizer* StudioMochilaPanel::quadro(const wxString& titulo, wxSizer*& dentro)
{
    auto* caixa = new wxStaticBoxSizer(wxVERTICAL, this, titulo);
    caixa->GetStaticBox()->SetFont(caixa->GetStaticBox()->GetFont().Bold());
    dentro = caixa;
    return caixa;
}

StudioMochilaPanel::StudioMochilaPanel(wxWindow* parent)
    : wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL)
{
    aba_aberta() = this;
    SetScrollRate(0, FromDIP(16));
    const int borda = FromDIP(16);
    auto* principal = new wxBoxSizer(wxVERTICAL);

    auto* titulo = new wxStaticText(this, wxID_ANY, tx("Mochila de Nerd 3D"));
    titulo->SetFont(titulo->GetFont().Bold().Scaled(1.6f));
    titulo->SetForegroundColour(wxColour(240, 122, 16));
    principal->Add(titulo, 0, wxLEFT | wxRIGHT | wxTOP, borda);
    auto* sub = new wxStaticText(this, wxID_ANY, tx("Studio dos Mochileiros: a versão, a fila deste computador, as contas ligadas e a ajuda."));
    principal->Add(sub, 0, wxLEFT | wxRIGHT | wxTOP, borda / 2);

    auto* colunas = new wxBoxSizer(wxHORIZONTAL);

    // Esquerda: a fila deste computador, o quadro maior
    wxSizer* fila = nullptr;
    wxSizer* q_fila = quadro(tx("Fila deste computador"), fila);
    fila->Add(new wxStaticText(this, wxID_ANY, tx("Ponha placas fatiadas na fila (botão Mochila de Nerd > Pôr na fila deste computador) e "
                                                   "mande uma de cada vez. Mandar abre o arquivo no Studio; daí é o Imprimir placa de sempre.")),
              0, wxALL, FromDIP(8));
    m_fila_vazia = new wxStaticText(this, wxID_ANY, tx("A fila está vazia."));
    m_fila_vazia->SetForegroundColour(wxColour(130, 130, 130));
    fila->Add(m_fila_vazia, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    m_lista = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxSize(-1, FromDIP(300)), wxLC_REPORT | wxLC_SINGLE_SEL);
    m_lista->AppendColumn(tx("#"), wxLIST_FORMAT_LEFT, FromDIP(36));
    m_lista->AppendColumn(tx("Arquivo"), wxLIST_FORMAT_LEFT, FromDIP(300));
    m_lista->AppendColumn(tx("Placa"), wxLIST_FORMAT_LEFT, FromDIP(60));
    m_lista->AppendColumn(tx("Entrou em"), wxLIST_FORMAT_LEFT, FromDIP(130));
    fila->Add(m_lista, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(8));
    m_lista->Bind(wxEVT_LIST_ITEM_ACTIVATED, [this](wxListEvent&) { abrir_e_imprimir(); });

    auto* botoes = new wxBoxSizer(wxHORIZONTAL);
    auto botao = [this, botoes](const char* texto_botao, std::function<void()> faz) {
        auto* b = new wxButton(this, wxID_ANY, tx(texto_botao));
        b->Bind(wxEVT_BUTTON, [faz](wxCommandEvent&) { faz(); });
        botoes->Add(b, 0, wxRIGHT, FromDIP(6));
        return b;
    };
    auto* mandar = botao("Mandar a escolhida", [this]() { abrir_e_imprimir(); });
    mandar->SetToolTip(tx("Abre o arquivo no Studio, na Pré-visualizar. Daí é tocar em Imprimir placa."));
    botao("Subir", [this]() { int i = escolhido(); if (i > 0) mover(i, i - 1); });
    botao("Descer", [this]() { int i = escolhido(); if (i >= 0 && i + 1 < (int) m_esperando.size()) mover(i, i + 1); });
    botao("Tirar da fila", [this]() { tirar(); });
    botao("Limpar as já mandadas", [this]() { limpar_mandadas(); });
    fila->Add(botoes, 0, wxALL, FromDIP(8));

    // 1.12.07: avisar quando a impressora terminar e oferecer a próxima
    auto* l_aviso = new wxBoxSizer(wxHORIZONTAL);
    m_aviso_livre = new wxCheckBox(this, wxID_ANY, tx("Avisar quando esta impressora terminar e oferecer a próxima:"));
    m_aviso_livre->SetToolTip(tx("O Studio não manda sozinho: a peça que acabou está na mesa. Ele avisa, você tira a peça "
                                 "e toca em Mandar a próxima."));
    m_imp_aviso = new wxChoice(this, wxID_ANY);
    l_aviso->Add(m_aviso_livre, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    l_aviso->Add(m_imp_aviso, 1, wxALIGN_CENTER_VERTICAL);
    fila->Add(l_aviso, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    if (AppConfig* cfg = wxGetApp().app_config)
        m_aviso_livre->SetValue(cfg->get("studio_fila_avisar") == "1");
    m_aviso_livre->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        if (AppConfig* cfg = wxGetApp().app_config) {
            cfg->set("studio_fila_avisar", m_aviso_livre->GetValue() ? "1" : "0");
            cfg->save();
        }
        m_estava_imprimindo = false;
    });
    m_imp_aviso->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        const int s = m_imp_aviso->GetSelection();
        if (AppConfig* cfg = wxGetApp().app_config) {
            cfg->set("studio_fila_impressora", s > 0 && s < (int) m_imp_ids.size() ? m_imp_ids[s] : "");
            cfg->save();
        }
        m_estava_imprimindo = false;
    });
    m_vigia = new wxTimer(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { vigiar(); }, m_vigia->GetId());
    m_vigia->Start(10000);
    colunas->Add(q_fila, 3, wxEXPAND | wxRIGHT, borda);

    // Direita: versão, contas e ajuda
    auto* direita = new wxBoxSizer(wxVERTICAL);
    wxSizer* versao = nullptr;
    wxSizer* q_versao = quadro(tx("Versão do Studio"), versao);
    m_versao = new wxStaticText(this, wxID_ANY, tx("v" + GUI_App::studio_versao_na_tela()));
    m_versao->SetFont(m_versao->GetFont().Bold().Scaled(1.4f));
    versao->Add(m_versao, 0, wxALL, FromDIP(8));
    m_versao_situacao = new wxStaticText(this, wxID_ANY, wxEmptyString);
    versao->Add(m_versao_situacao, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    auto* bv = new wxBoxSizer(wxHORIZONTAL);
    auto* procurar = new wxButton(this, wxID_ANY, tx("Procurar versão nova"));
    procurar->Bind(wxEVT_BUTTON, [](wxCommandEvent&) { wxGetApp().studio_procurar_versao_nova(true); });
    auto* copiar = new wxButton(this, wxID_ANY, tx("Copiar dados para o suporte"));
    copiar->SetToolTip(tx("Copia a versão, o sistema e a conta para colar na conversa com a equipe."));
    copiar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { copiar_para_o_suporte(); });
    bv->Add(procurar, 0, wxRIGHT, FromDIP(6));
    bv->Add(copiar, 0);
    versao->Add(bv, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    direita->Add(q_versao, 0, wxEXPAND | wxBOTTOM, borda);

    wxSizer* contas = nullptr;
    wxSizer* q_contas = quadro(tx("Contas ligadas"), contas);
    m_contas = new wxStaticText(this, wxID_ANY, wxEmptyString);
    contas->Add(m_contas, 0, wxALL, FromDIP(8));
    auto* ir = new wxButton(this, wxID_ANY, tx("Ligar ou desligar contas (aba Dispositivo)"));
    ir->Bind(wxEVT_BUTTON, [](wxCommandEvent&) {
        if (wxGetApp().mainframe) wxGetApp().mainframe->select_tab(wxString(TAB_ID_MONITOR));
    });
    contas->Add(ir, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    direita->Add(q_contas, 0, wxEXPAND | wxBOTTOM, borda);

    wxSizer* ajuda = nullptr;
    wxSizer* q_ajuda = quadro(tx("Ajuda e novidades"), ajuda);
    ajuda->Add(new wxStaticText(this, wxID_ANY, tx("Os Ajustes do Nerd ficam nas configurações do processo, na aba Mochila de Nerd 3D.\n"
                                                    "O botão laranja Mochila de Nerd, ao lado do Imprimir placa, manda para a Fila da Farm do portal.")),
               0, wxALL, FromDIP(8));
    auto* portal = new wxButton(this, wxID_ANY, tx("Abrir o portal Mochila de Nerd"));
    portal->Bind(wxEVT_BUTTON, [](wxCommandEvent&) {
        std::string url = wxGetApp().studio_endereco_do_portal();
        if (url.empty()) url = "https://mochiladenerd.com.br";
        wxLaunchDefaultBrowser(tx(url));
    });
    ajuda->Add(portal, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    direita->Add(q_ajuda, 0, wxEXPAND);

    colunas->Add(direita, 2, wxEXPAND);
    principal->Add(colunas, 1, wxEXPAND | wxALL, borda);
    SetSizer(principal);

    Bind(wxEVT_SHOW, [this](wxShowEvent& e) {
        if (e.IsShown()) atualizar();
        e.Skip();
    });
    atualizar();
}

void StudioMochilaPanel::atualizar()
{
    // Versão
    const std::string nova = wxGetApp().studio_versao_nova;
    m_versao_situacao->SetLabel(nova.empty() ? tx("Para conferir se há uma mais nova, toque em Procurar versão nova.")
                                             : tx("Versão nova no portal: " + nova + ". Toque em Procurar versão nova para baixar."));
    m_versao_situacao->SetForegroundColour(nova.empty() ? wxColour(110, 110, 110) : wxColour(217, 104, 15));

    // Contas
    std::string c;
    NetworkAgent* agente = wxGetApp().getAgent();
    if (agente && agente->is_user_login(ORCA_CLOUD_PROVIDER)) {
        std::string quem = agente->get_user_nickname(ORCA_CLOUD_PROVIDER);
        if (quem.empty()) quem = agente->get_user_name(ORCA_CLOUD_PROVIDER);
        c += "Portal Mochila de Nerd: entrou" + (quem.empty() ? std::string() : " como " + quem);
    } else {
        c += "Portal Mochila de Nerd: não entrou";
    }
    c += "\n";
    c += (agente && agente->is_user_login(BBL_CLOUD_PROVIDER)) ? "Bambu Lab: ligada neste computador" : "Bambu Lab: não ligada";
    m_contas->SetLabel(tx(c));

    encher_fila();
    encher_impressoras();
    Layout();
    FitInside();
}

// As impressoras deste computador (Bambu da conta ligada e as da rede), sem as do portal: a Farm cuida delas.
void StudioMochilaPanel::encher_impressoras()
{
    if (!m_imp_aviso) return;
    std::string guardada;
    if (AppConfig* cfg = wxGetApp().app_config) guardada = cfg->get("studio_fila_impressora");
    const int antes = m_imp_aviso->GetSelection();
    if (antes > 0 && antes < (int) m_imp_ids.size()) guardada = m_imp_ids[antes];
    m_imp_aviso->Clear();
    m_imp_ids.clear();
    m_imp_aviso->Append(tx("Escolha a impressora"));
    m_imp_ids.push_back("");
    int sel = 0;
    DeviceManager* dev = wxGetApp().getDeviceManager();
    if (dev) {
        for (auto& par : dev->get_my_machine_list()) {
            MachineObject* obj = par.second;
            if (!obj || obj->studio_do_portal) continue;
            m_imp_aviso->Append(tx(obj->get_dev_name().empty() ? obj->get_dev_id() : obj->get_dev_name()));
            m_imp_ids.push_back(obj->get_dev_id());
            if (obj->get_dev_id() == guardada) sel = (int) m_imp_ids.size() - 1;
        }
    }
    if (m_imp_ids.size() == 1) m_imp_aviso->SetString(0, tx("Nenhuma impressora deste computador"));
    m_imp_aviso->SetSelection(sel);
}

void StudioMochilaPanel::vigiar()
{
    if (!m_aviso_livre || !m_aviso_livre->GetValue() || m_perguntando) return;
    const int s = m_imp_aviso ? m_imp_aviso->GetSelection() : 0;
    if (s <= 0 || s >= (int) m_imp_ids.size()) return;
    DeviceManager* dev = wxGetApp().getDeviceManager();
    if (!dev) return;
    auto lista = dev->get_my_machine_list();
    auto achou = lista.find(m_imp_ids[s]);
    if (achou == lista.end() || !achou->second) return;
    MachineObject* obj = achou->second;
    const bool imprimindo = obj->is_in_printing();
    const bool terminou = m_estava_imprimindo && !imprimindo;
    m_estava_imprimindo = imprimindo;
    if (!terminou) return;
    encher_fila();
    if (m_esperando.empty()) return;
    const std::string nome = obj->get_dev_name().empty() ? obj->get_dev_id() : obj->get_dev_name();
    const Item& prox = m_esperando[0];
    m_perguntando = true;
    if (wxGetApp().mainframe) wxGetApp().mainframe->RequestUserAttention();
    MessageDialog dlg(this, tx(nome + " terminou.\n\nTire a peça da mesa antes. A próxima da fila é " + prox.nome + " (placa " +
                               std::to_string(prox.placa) + ")."),
                      tx("Fila deste computador"), wxYES_NO | wxICON_INFORMATION);
    dlg.SetButtonLabel(wxID_YES, tx("Mandar a próxima"));
    dlg.SetButtonLabel(wxID_NO, tx("Agora não"));
    const int r = dlg.ShowModal();
    m_perguntando = false;
    if (r == wxID_YES) abrir_e_imprimir(0, m_imp_ids[s]);
}

void StudioMochilaPanel::encher_fila()
{
    const std::string antes = (escolhido() >= 0) ? m_esperando[escolhido()].id : std::string();
    m_esperando.clear();
    m_mandadas = 0;
    for (const auto& it : ler()) {
        if (it.mandado_em.empty()) m_esperando.push_back(it);
        else ++m_mandadas;
    }
    m_lista->DeleteAllItems();
    long volta = -1;
    for (size_t i = 0; i < m_esperando.size(); ++i) {
        const Item& it = m_esperando[i];
        long l = m_lista->InsertItem((long) i, wxString::Format("%d", (int) i + 1));
        m_lista->SetItem(l, 1, tx(it.nome));
        m_lista->SetItem(l, 2, wxString::Format("%d", it.placa));
        m_lista->SetItem(l, 3, tx(it.criado_em));
        if (!antes.empty() && it.id == antes) volta = l;
    }
    if (volta >= 0) m_lista->SetItemState(volta, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED);
    std::string vazia = m_esperando.empty() ? "A fila está vazia." : std::to_string(m_esperando.size()) + " na fila.";
    if (m_mandadas > 0) vazia += " Já mandadas: " + std::to_string(m_mandadas) + ".";
    m_fila_vazia->SetLabel(tx(vazia));
}

int StudioMochilaPanel::escolhido() const
{
    if (!m_lista) return -1;
    long l = m_lista->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (l < 0 || l >= (long) m_esperando.size()) return -1;
    return (int) l;
}

void StudioMochilaPanel::mover(int de, int para)
{
    if (de < 0 || para < 0 || de >= (int) m_esperando.size() || para >= (int) m_esperando.size()) return;
    const std::string a = m_esperando[de].id, b = m_esperando[para].id;
    auto itens = ler();
    int ia = -1, ib = -1;
    for (int i = 0; i < (int) itens.size(); ++i) {
        if (itens[i].id == a) ia = i;
        if (itens[i].id == b) ib = i;
    }
    if (ia < 0 || ib < 0) return;
    std::swap(itens[ia], itens[ib]);
    gravar(itens);
    encher_fila();
    if (para < m_lista->GetItemCount())
        m_lista->SetItemState(para, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED);
}

void StudioMochilaPanel::abrir_e_imprimir(int forcar, const std::string& impressora)
{
    int i = forcar >= 0 ? forcar : escolhido();
    if (i < 0 && !m_esperando.empty()) i = 0;   // nenhuma escolhida: a primeira da fila
    if (i < 0) return;
    const Item escolhida = m_esperando[i];
    boost::system::error_code ec;
    if (!fs::exists(escolhida.arquivo, ec)) {
        MessageDialog dlg(this, tx("O arquivo desta placa não está mais na pasta da fila. Ela vai sair da fila."),
                          tx("Fila deste computador"), wxOK | wxICON_WARNING);
        dlg.ShowModal();
        auto itens = ler();
        itens.erase(std::remove_if(itens.begin(), itens.end(), [&](const Item& x) { return x.id == escolhida.id; }), itens.end());
        gravar(itens);
        encher_fila();
        return;
    }
    auto itens = ler();
    for (auto& x : itens)
        if (x.id == escolhida.id) x.mandado_em = agora_na_tela();
    gravar(itens);
    encher_fila();

    Plater* plater = wxGetApp().plater();
    if (!plater) return;
    plater->load_project(tx(escolhida.arquivo));
    if (wxGetApp().mainframe)
        wxGetApp().mainframe->select_tab(wxString(TAB_ID_PREVIEW));
    if (!impressora.empty()) {
        // Veio do aviso: a impressora que terminou já fica escolhida e abre o Imprimir placa
        if (DeviceManager* dev = wxGetApp().getDeviceManager()) dev->set_selected_machine(impressora);
        plater->CallAfter([plater]() {
            plater->apply_background_progress();
            wxPostEvent(plater, SimpleEvent(EVT_GLTOOLBAR_PRINT_PLATE));
        });
    }
}

void StudioMochilaPanel::tirar()
{
    const int i = escolhido();
    if (i < 0) return;
    const Item escolhida = m_esperando[i];
    MessageDialog dlg(this, tx("Tirar " + escolhida.nome + " (placa " + std::to_string(escolhida.placa) + ") da fila?"),
                      tx("Fila deste computador"), wxYES_NO);
    if (dlg.ShowModal() != wxID_YES) return;
    auto itens = ler();
    itens.erase(std::remove_if(itens.begin(), itens.end(), [&](const Item& x) { return x.id == escolhida.id; }), itens.end());
    gravar(itens);
    boost::system::error_code ec;
    fs::remove(escolhida.arquivo, ec);
    encher_fila();
}

void StudioMochilaPanel::limpar_mandadas()
{
    auto itens = ler();
    std::vector<Item> ficam;
    for (const auto& x : itens) {
        if (x.mandado_em.empty()) {
            ficam.push_back(x);
        } else {
            boost::system::error_code ec;
            fs::remove(x.arquivo, ec);
        }
    }
    gravar(ficam);
    encher_fila();
}

void StudioMochilaPanel::copiar_para_o_suporte()
{
    std::string t = "Studio dos Mochileiros " + GUI_App::studio_versao_na_tela() + "\n";
    t += "Sistema: " + into_u8(wxGetOsDescription()) + "\n";
    NetworkAgent* agente = wxGetApp().getAgent();
    if (agente && agente->is_user_login(ORCA_CLOUD_PROVIDER)) {
        std::string quem = agente->get_user_name(ORCA_CLOUD_PROVIDER);
        t += "Conta no portal: " + (quem.empty() ? std::string("entrou") : quem) + "\n";
    } else {
        t += "Conta no portal: não entrou\n";
    }
    t += std::string("Bambu Lab: ") + ((agente && agente->is_user_login(BBL_CLOUD_PROVIDER)) ? "ligada" : "não ligada") + "\n";
    if (!wxGetApp().studio_versao_nova.empty())
        t += "Versão nova no portal: " + wxGetApp().studio_versao_nova + "\n";
    if (wxTheClipboard->Open()) {
        wxTheClipboard->SetData(new wxTextDataObject(tx(t)));
        wxTheClipboard->Close();
        MessageDialog dlg(this, tx("Copiado. É só colar na conversa com a equipe.\n\n" + t), tx("Dados para o suporte"),
                          wxOK | wxICON_INFORMATION);
        dlg.ShowModal();
    }
}

}} // namespace Slic3r::GUI
