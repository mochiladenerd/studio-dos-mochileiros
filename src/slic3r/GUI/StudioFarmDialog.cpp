#include "StudioTema.hpp"
#include "StudioFarmDialog.hpp"
#include "StudioLoteDialog.hpp"

#include <algorithm>
#include <cctype>
#include <map>

#include <wx/sizer.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/weakref.h>

#include "GUI.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "Plater.hpp"
#include "PartPlate.hpp"
#include "Jobs/PrintJob.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/ComboBox.hpp"
#include "Widgets/Label.hpp"
#include "libslic3r/PresetBundle.hpp"

namespace Slic3r { namespace GUI {

namespace {

wxString tx(const std::string& s) { return wxString::FromUTF8(s.c_str()); }

// "Anycubic Kobra X" e "anycubic kobra-x" são o mesmo modelo: só letras e números, em minúscula.
std::string sem_enfeite(const std::string& s)
{
    std::string r;
    for (unsigned char c : s)
        if (std::isalnum(c))
            r += (char) std::tolower(c);
    return r;
}

bool ocupada(const std::string& estado)
{
    static const char* estados[] = {"printing", "running", "preparing", "prepare", "paused", "pause", "busy"};
    for (const char* e : estados)
        if (estado == e)
            return true;
    return false;
}

wxString estado_na_tela(const GUI_App::StudioImpressoraDaFarm& i)
{
    if (!i.online)
        return tx("desligada");
    static const std::map<std::string, std::string> nomes = {
        {"", "livre"}, {"idle", "livre"}, {"ready", "livre"}, {"standby", "livre"},
        {"printing", "imprimindo"}, {"running", "imprimindo"}, {"busy", "ocupada"},
        {"preparing", "preparando"}, {"prepare", "preparando"},
        {"paused", "pausada"}, {"pause", "pausada"},
        {"finish", "terminou"}, {"finished", "terminou"}, {"complete", "terminou"},
        {"failed", "falhou"}, {"error", "com erro"}};
    const auto it = nomes.find(i.estado);
    wxString t = tx(it != nomes.end() ? it->second : i.estado);
    if (ocupada(i.estado) && i.progresso >= 0)
        t += wxString::Format(" %d%%", i.progresso);
    return t;
}

// O índice da impressora em cada folha da árvore.
struct Folha : public wxTreeItemData
{
    explicit Folha(int i) : indice(i) {}
    int indice;
};

} // namespace

void StudioFarmDialog::abrir(Plater* plater)
{
    if (!plater)
        return;
    StudioFarmDialog dlg(plater);
    dlg.ShowModal();
}

StudioFarmDialog::StudioFarmDialog(Plater* plater)
    : DPIDialog(static_cast<wxWindow*>(wxGetApp().mainframe), wxID_ANY, tx("Enviar para a Farm"), wxDefaultPosition,
                wxDefaultSize, wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    , m_plater(plater)
{
    SetFont(wxGetApp().normal_font());
    SetBackgroundColour(*wxWHITE);

    if (PresetBundle* pb = wxGetApp().preset_bundle) {
        const auto& cfg = pb->printers.get_edited_preset().config;
        if (cfg.has("printer_model"))
            m_modelo_fatiado = cfg.opt_string("printer_model");
    }

    auto* topo = new wxBoxSizer(wxVERTICAL);
    const int borda = FromDIP(16);

    // Padrão de modal do portal: título, linha, conteúdo, linha e os botões à esquerda com o principal primeiro.
    auto* titulo = new wxStaticText(this, wxID_ANY, tx("Enviar para a Farm"));
    titulo->SetFont(Label::Head_16);
    topo->Add(titulo, 0, wxLEFT | wxRIGHT | wxTOP, borda);
    topo->Add(new wxStaticLine(this), 0, wxEXPAND | wxALL, borda / 2);

    const int placa = m_plater->get_partplate_list().get_curr_plate_index() + 1;
    wxString resumo = wxString::Format(tx("Placa %d"), placa);
    const wxString projeto = m_plater->get_project_name();
    if (!projeto.empty())
        resumo += tx(" - ") + projeto;
    if (!m_modelo_fatiado.empty())
        resumo += tx(" - fatiada para ") + tx(m_modelo_fatiado);
    m_resumo = new wxStaticText(this, wxID_ANY, resumo);
    topo->Add(m_resumo, 0, wxLEFT | wxRIGHT, borda);

    auto* rotulo_lista = new wxStaticText(this, wxID_ANY, tx("Impressoras da Farm"));
    rotulo_lista->SetFont(Label::Head_14);
    topo->Add(rotulo_lista, 0, wxLEFT | wxRIGHT | wxTOP, borda);
    m_arvore = new wxTreeCtrl(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(520), FromDIP(300)),
                              wxTR_HAS_BUTTONS | wxTR_HIDE_ROOT | wxTR_SINGLE | wxTR_NO_LINES | wxTR_FULL_ROW_HIGHLIGHT);
    m_arvore->AddRoot("Farm");
    m_arvore->AppendItem(m_arvore->GetRootItem(), tx("Buscando as impressoras da Farm no portal..."));
    m_arvore->Bind(wxEVT_TREE_SEL_CHANGED, [this](wxTreeEvent&) { atualizar(); });
    topo->Add(m_arvore, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, borda / 2 + borda / 4);

    auto* rotulo_destino = new wxStaticText(this, wxID_ANY, tx("Para onde vai"));
    rotulo_destino->SetFont(Label::Head_14);
    topo->Add(rotulo_destino, 0, wxLEFT | wxRIGHT | wxTOP, borda);
    m_destino = new ComboBox(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(520), -1), 0, nullptr,
                             wxCB_READONLY);
    m_destino->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent&) {
        // "Enviar para um lote..." abre a busca dos lotes; cancelada sem lote, volta ao destino de antes.
        const int sel = m_destino->GetSelection();
        if (sel >= 0 && sel < (int) m_destinos.size() && m_destinos[sel] == "lote") {
            CallAfter([this]() {
                std::pair<std::string, std::string> lote = m_lote;
                if (studio_escolher_lote(this, lote)) {
                    m_lote = lote;
                    montar_destinos();
                } else if (m_lote.first.empty()) {
                    m_destino->SetSelection(m_destino_anterior);
                }
                m_destino_anterior = m_destino->GetSelection();
                atualizar();
            });
            return;
        }
        m_destino_anterior = sel;
        atualizar();
    });
    topo->Add(m_destino, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, borda / 2);

    m_aviso = new wxStaticText(this, wxID_ANY, wxEmptyString);
    m_aviso->SetForegroundColour(wxColour(180, 86, 15));
    topo->Add(m_aviso, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, borda);

    topo->Add(new wxStaticLine(this), 0, wxEXPAND | wxALL, borda / 2);
    auto* botoes = new wxBoxSizer(wxHORIZONTAL);
    m_enviar = new Button(this, tx("Enviar"));
    m_enviar->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
    m_enviar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { enviar(); });
    m_cancelar = new Button(this, _L("Cancel"));
    m_cancelar->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
    m_cancelar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
    botoes->Add(m_enviar, 0, wxRIGHT, FromDIP(8));
    botoes->Add(m_cancelar, 0);
    topo->Add(botoes, 0, wxLEFT | wxRIGHT | wxBOTTOM, borda);

    SetSizer(topo);
    montar_destinos();
    atualizar();
    Layout();
    Fit();
    CentreOnParent();
    wxGetApp().UpdateDlgDarkUI(this); studio_tema_vivo(this);

    wxWeakRef<StudioFarmDialog> eu(this);
    wxGetApp().studio_impressoras_da_farm([eu](bool ok, std::vector<Impressora> lista) {
        if (!eu)
            return;
        eu->m_lista_chegou = true;
        eu->m_impressoras  = std::move(lista);
        eu->montar_arvore();
        if (!ok) {
            eu->m_arvore->DeleteChildren(eu->m_arvore->GetRootItem());
            eu->m_arvore->AppendItem(eu->m_arvore->GetRootItem(),
                                     tx("O portal não respondeu. Confira a internet e a conta dos Mochileiros."));
        }
        eu->atualizar();
    });
}

void StudioFarmDialog::on_dpi_changed(const wxRect&)
{
    Layout();
    Refresh();
}

int StudioFarmDialog::mesmo_modelo(const Impressora& i) const
{
    // Perfil que não é Bambu nunca serve para uma Bambu (lá o modelo vem como o código da Bambu, N2S, N1...).
    if (i.marca.empty() || i.marca == "bambu")
        return -1;
    if (m_modelo_fatiado.empty() || i.modelo.empty())
        return 0;
    return sem_enfeite(i.modelo) == sem_enfeite(m_modelo_fatiado) ? 1 : -1;
}

void StudioFarmDialog::montar_arvore()
{
    const auto raiz = m_arvore->GetRootItem();
    m_arvore->DeleteChildren(raiz);
    if (m_impressoras.empty()) {
        m_arvore->AppendItem(raiz, tx("Nenhuma impressora da Farm nesta conta."));
        return;
    }
    // Pela ordem do grupo de impressora e, dentro dele, pelo nome (como na Fila da Farm).
    std::vector<int> ordem(m_impressoras.size());
    for (size_t k = 0; k < ordem.size(); ++k)
        ordem[k] = (int) k;
    std::sort(ordem.begin(), ordem.end(), [this](int a, int b) {
        const auto &x = m_impressoras[a], &y = m_impressoras[b];
        if (x.grupo_seq != y.grupo_seq) return x.grupo_seq < y.grupo_seq;
        if (x.grupo != y.grupo) return x.grupo < y.grupo;
        return x.nome < y.nome;
    });
    std::map<std::string, int> quantas;
    for (const auto& i : m_impressoras)
        quantas[i.grupo]++;

    wxTreeItemId grupo_atual, sugerida;
    std::string  nome_do_grupo = "\x01";
    for (int k : ordem) {
        const auto& i = m_impressoras[k];
        if (i.grupo != nome_do_grupo) {
            nome_do_grupo = i.grupo;
            grupo_atual   = m_arvore->AppendItem(raiz, (i.grupo.empty() ? tx("Outras") : tx(i.grupo)) +
                                                           wxString::Format(" (%d)", quantas[i.grupo]));
            m_arvore->SetItemBold(grupo_atual, true);
        }
        wxString texto = tx(i.nome.empty() ? i.id : i.nome);
        if (!i.codigo.empty() && i.codigo != i.nome)
            texto += tx(" (") + tx(i.codigo) + tx(")");
        if (!i.modelo.empty())
            texto += tx(" - ") + tx(i.modelo);
        texto += tx(" - ") + estado_na_tela(i);
        if (mesmo_modelo(i) < 0)
            texto += tx(" - outro modelo");
        const auto item = m_arvore->AppendItem(grupo_atual, texto, -1, -1, new Folha(k));
        if (mesmo_modelo(i) < 0 || !i.online)
            m_arvore->SetItemTextColour(item, wxColour(144, 144, 144));
        // Já deixa escolhida a primeira livre do mesmo modelo.
        if (!sugerida.IsOk() && mesmo_modelo(i) >= 0 && i.online && !ocupada(i.estado))
            sugerida = item;
    }
    m_arvore->ExpandAll();
    if (sugerida.IsOk()) {
        m_arvore->SelectItem(sugerida);
        m_arvore->EnsureVisible(sugerida);
    }
}

void StudioFarmDialog::montar_destinos()
{
    // Hugo, 04/12/2026: os lotes não entram no combo (vão ser muitos); "Enviar para um lote..." abre a busca.
    const int antes = m_destino->GetSelection();
    // 1.12.02 (Hugo, 09/12/2026): "aprovacao" entra na Fila parado, esperando alguém liberar no portal.
    m_destinos = {"agora", "separacao", "fila", "aprovacao", "lote", "novo_lote", "exportar"};
    m_rotulos  = {tx("Imprimir agora nesta impressora"),
                  tx("Mandar para a Fila (separação) - a Fila escolhe a impressora livre do modelo"),
                  tx("Pôr na fila desta impressora (vai quando ela estiver livre)"),
                  tx("Mandar para aprovação no portal (só imprime depois que alguém liberar)"),
                  m_lote.first.empty() ? tx("Enviar para um lote...") : tx("Enviar para o lote: ") + tx(m_lote.second),
                  tx("Criar um novo lote..."),
                  tx("Exportar .gcode.3mf (salvar no computador)")};
    m_destino->Clear();
    for (const auto& r : m_rotulos)
        m_destino->Append(r);
    m_destino->SetSelection(antes >= 0 && antes < (int) m_rotulos.size() ? antes : 0);
    atualizar();
}

const StudioFarmDialog::Impressora* StudioFarmDialog::escolhida() const
{
    const auto item = m_arvore ? m_arvore->GetSelection() : wxTreeItemId();
    if (!item.IsOk())
        return nullptr;
    const auto* folha = dynamic_cast<Folha*>(m_arvore->GetItemData(item));
    if (!folha || folha->indice < 0 || folha->indice >= (int) m_impressoras.size())
        return nullptr;
    return &m_impressoras[folha->indice];
}

std::string StudioFarmDialog::destino() const
{
    const int sel = m_destino ? m_destino->GetSelection() : -1;
    const std::string d = (sel >= 0 && sel < (int) m_destinos.size()) ? m_destinos[sel] : std::string();
    return d == "lote" ? m_lote.first : d;   // o portal recebe o id do lote no destino
}

std::string StudioFarmDialog::chave_para(const std::string& d) const
{
    if (const Impressora* i = escolhida())
        return i->id;
    if (d == "agora" || d == "fila" || m_impressoras.empty())
        return std::string();
    for (const auto& i : m_impressoras)
        if (mesmo_modelo(i) > 0)
            return i.id;
    return m_impressoras.front().id;
}

void StudioFarmDialog::atualizar()
{
    if (!m_enviar || !m_aviso)
        return;
    const std::string d = destino();
    const Impressora* i = escolhida();
    wxString aviso;
    bool pode = !m_enviando;

    if (d == "exportar") {
        m_enviar->SetLabel(tx("Salvar"));
        aviso = tx("Salva a placa fatiada (.gcode.3mf) no computador, sem mandar para a Farm.");
    } else {
        m_enviar->SetLabel(tx("Enviar"));
        if (!m_lista_chegou) {
            pode  = false;
            aviso = tx("Buscando as impressoras da Farm...");
        } else if (m_impressoras.empty()) {
            pode  = false;
            aviso = tx("Esta conta não tem impressoras da Farm. Use Exportar .gcode.3mf ou o Imprimir de sempre no menu do botão.");
        } else if (d == "agora" || d == "fila") {
            if (!i) {
                pode  = false;
                aviso = tx("Escolha a impressora na lista.");
            } else if (mesmo_modelo(*i) < 0) {
                // Mandar o G-code de um modelo para outro pode bater o bico na mesa: não deixa.
                pode  = false;
                aviso = tx("A placa foi fatiada para ") + tx(m_modelo_fatiado.empty() ? "outro modelo" : m_modelo_fatiado) +
                        tx(" e esta impressora é ") + tx(i->modelo.empty() ? "de outro modelo" : i->modelo) +
                        tx(". Escolha uma do mesmo modelo, fatie com o perfil dela ou use Mandar para a Fila (separação).");
            } else if (d == "agora" && !i->online) {
                pode  = false;
                aviso = tx("Esta impressora está desligada. Use Pôr na fila desta impressora ou Mandar para a Fila (separação).");
            } else if (d == "agora" && ocupada(i->estado)) {
                pode  = false;
                aviso = tx("Esta impressora está ocupada. Use Pôr na fila desta impressora ou Mandar para a Fila (separação).");
            } else {
                if (mesmo_modelo(*i) == 0)
                    aviso = tx("Não deu para conferir o modelo: o perfil não diz para qual impressora foi fatiado. Confira antes de enviar.\n");
                aviso += d == "agora" ? tx("O portal confere se ela está livre e com a mesa limpa e manda na hora.")
                                      : tx("Vai para a Fila da Farm e sai quando esta impressora estiver livre.");
            }
        } else if (d == "novo_lote") {
            aviso = tx("Sobe a placa ao portal e abre no navegador a tela de lote novo da Fila da Farm, com o arquivo já escolhido.");
        } else if (d == "separacao") {
            aviso = tx("Vai para a Fila da Farm, que escolhe a primeira impressora livre do modelo do arquivo.");
        } else if (d == "aprovacao") {
            aviso = tx("Vai para a Fila da Farm parado, esperando aprovação: nada imprime até alguém tocar em Liberar no lote, no portal.");
        } else if (d.empty()) {
            pode  = false;
            aviso = tx("Escolha o lote em Enviar para um lote...");
        } else {
            aviso = tx("Junta a placa ao lote escolhido na Fila da Farm.");
        }
    }
    m_enviar->Enable(pode);
    m_aviso->SetLabel(aviso);
    m_aviso->Wrap(FromDIP(520));
    Layout();
}

void StudioFarmDialog::enviar()
{
    if (m_enviando)
        return;
    const std::string d = destino();
    if (d == "exportar") {
        // A função do próprio Orca ("Exportar arquivo fatiado da placa"): escolhe a pasta e salva o .gcode.3mf.
        Plater* plater = m_plater;
        EndModal(wxID_OK);
        wxGetApp().CallAfter([plater]() { plater->export_gcode_3mf(); });
        return;
    }
    if (d == "novo_lote") {
        // Como o "Mandar para várias" da janela da Bambu: sobe o arquivo e o portal devolve a tela do lote novo.
        const int indice = m_plater->get_partplate_list().get_curr_plate_index();
        if (m_plater->send_gcode(indice) < 0) {
            MessageDialog dlg(this, _L("Abnormal print file data. Please slice again"), _L("Send Failed"), wxOK | wxICON_ERROR);
            dlg.ShowModal();
            return;
        }
        PrintPrepareData dados;
        m_plater->get_print_job_data(&dados);
        m_enviando = true;
        atualizar();
        m_enviar->SetLabel(tx("Subindo o arquivo..."));
        wxWeakRef<StudioFarmDialog> eu(this);
        wxGetApp().studio_subir_para_a_farm(dados._3mf_path.string(), indice + 1, into_u8(m_plater->get_project_name()),
            [eu](bool ok, std::string msg, std::string url) {
                if (ok)
                    wxLaunchDefaultBrowser(from_u8(url));
                if (!eu)
                    return;
                eu->m_enviando = false;
                if (ok) {
                    eu->EndModal(wxID_OK);
                } else {
                    eu->atualizar();
                    MessageDialog dlg(eu, tx(msg), _L("Send Failed"), wxOK | wxICON_ERROR);
                    dlg.ShowModal();
                }
            }, "novo_lote");
        return;
    }
    const std::string chave = chave_para(d);
    if (chave.empty() || d.empty())
        return;

    const int indice = m_plater->get_partplate_list().get_curr_plate_index();
    // Como na janela da Bambu: grava a placa fatiada num .3mf temporário com o G-code dentro.
    if (m_plater->send_gcode(indice) < 0) {
        MessageDialog dlg(this, _L("Abnormal print file data. Please slice again"), _L("Send Failed"), wxOK | wxICON_ERROR);
        dlg.ShowModal();
        return;
    }
    PrintPrepareData dados;
    m_plater->get_print_job_data(&dados);

    m_enviando = true;
    m_enviar->SetLabel(tx("Mandando..."));
    atualizar();
    m_enviar->SetLabel(tx("Mandando..."));

    std::map<std::string, std::string> opcoes;
    opcoes["destino"] = d;
    wxWeakRef<StudioFarmDialog> eu(this);
    wxGetApp().studio_mandar_para_a_farm(chave, dados._3mf_path.string(), indice + 1, into_u8(m_plater->get_project_name()),
        opcoes, [eu](bool ok, std::string msg) {
            if (!eu) {
                // A janela já foi fechada: avisa assim mesmo, para ninguém mandar de novo sem saber.
                MessageDialog dlg(wxGetApp().mainframe, tx(msg), tx("Enviar para a Farm"),
                                  wxOK | (ok ? wxICON_INFORMATION : wxICON_ERROR));
                dlg.ShowModal();
                return;
            }
            eu->m_enviando = false;
            if (ok) {
                MessageDialog dlg(eu, tx(msg), tx("Enviar para a Farm"), wxOK | wxICON_INFORMATION);
                dlg.ShowModal();
                eu->EndModal(wxID_OK);
            } else {
                eu->atualizar();
                MessageDialog dlg(eu, tx(msg), _L("Send Failed"), wxOK | wxICON_ERROR);
                dlg.ShowModal();
            }
        });
}

}} // namespace Slic3r::GUI
