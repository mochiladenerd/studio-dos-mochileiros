#include "StudioPedidosMN.hpp"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <regex>

#include <wx/choice.h>
#include <wx/dialog.h>
#include <wx/listbox.h>
#include <wx/menu.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>
#include <wx/utils.h>
#include <wx/weakref.h>

#include <boost/filesystem.hpp>
#include <boost/nowide/fstream.hpp>
#include <ctime>
#include <iterator>
#include <nlohmann/json.hpp>

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "slic3r/Utils/Http.hpp"
#include "slic3r/Utils/NetworkAgent.hpp"
#include "slic3r/Utils/ICloudServiceAgent.hpp"
#include "Widgets/Button.hpp"
#include "libslic3r/Utils.hpp"

namespace Slic3r { namespace GUI {

using json = nlohmann::json;

namespace {

wxString tx(const std::string& s) { return wxString::FromUTF8(s.c_str()); }

const wxColour CINZA(110, 110, 110);
const wxColour LARANJA(240, 122, 16);

std::string texto_de(const json& j, const char* k)
{
    if (!j.is_object() || !j.contains(k)) return {};
    const json& v = j[k];
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number_integer()) return std::to_string(v.get<long long>());
    return {};
}

int numero_de(const json& j, const char* k)
{
    if (!j.is_object() || !j.contains(k)) return 0;
    const json& v = j[k];
    if (v.is_number()) return v.get<int>();
    if (v.is_string()) { try { return std::stoi(v.get<std::string>()); } catch (...) {} }
    return 0;
}

std::string tempo_curto(long s)
{
    if (s <= 0) return "";
    const long h = s / 3600, m = (s % 3600) / 60;
    return h ? std::to_string(h) + "h" + (m < 10 ? "0" : "") + std::to_string(m) : std::to_string(m) + " min";
}

std::shared_ptr<ICloudServiceAgent> nuvem()
{
    NetworkAgent* agent = wxGetApp().getAgent();
    return agent ? agent->get_cloud_agent() : nullptr;
}

std::string motivo(unsigned status, const std::string& body)
{
    std::string m = status == 401 ? "Entre de novo com a conta dos Mochileiros."
                  : status == 0   ? "Sem conexão com o portal agora."
                                  : "O portal não respondeu do jeito esperado.";
    try { const std::string t = texto_de(json::parse(body), "texto"); if (!t.empty()) m = t; } catch (...) {}
    return m;
}

StudioPedidosMN* s_aberta = nullptr;
int s_mostrar = 0;

} // namespace

// ---- As idas ao portal ------------------------------------------------------------------------------------------

void StudioMN::get(const std::string& caminho, std::function<void(bool, std::string)> fim)
{
    auto n = nuvem();
    const std::string token = n ? n->get_access_token() : "";
    if (!n || token.empty()) {
        fim(false, "Entre com a conta dos Mochileiros para imprimir na Mochila de Nerd.");
        return;
    }
    Http::get(n->get_cloud_service_host() + caminho)
        .header("Authorization", "Bearer " + token)
        .timeout_connect(8)
        .timeout_max(40)
        .on_complete([fim](std::string body, unsigned) { wxGetApp().CallAfter([fim, body]() { fim(true, body); }); })
        .on_error([fim](std::string body, std::string, unsigned status) {
            const std::string m = motivo(status, body);
            wxGetApp().CallAfter([fim, m]() { fim(false, m); });
        })
        .perform();
}

void StudioMN::post_json(const std::string& caminho, const std::string& corpo, std::function<void(bool, std::string)> fim)
{
    auto n = nuvem();
    const std::string token = n ? n->get_access_token() : "";
    if (!n || token.empty()) {
        fim(false, "Entre com a conta dos Mochileiros para imprimir na Mochila de Nerd.");
        return;
    }
    Http::post(n->get_cloud_service_host() + caminho)
        .header("Authorization", "Bearer " + token)
        .header("Content-Type", "application/json")
        .set_post_body(corpo)
        .timeout_connect(8)
        .timeout_max(60)
        .on_complete([fim](std::string body, unsigned) { wxGetApp().CallAfter([fim, body]() { fim(true, body); }); })
        .on_error([fim](std::string body, std::string, unsigned status) {
            const std::string m = motivo(status, body);
            wxGetApp().CallAfter([fim, m]() { fim(false, m); });
        })
        .perform();
}

void StudioMN::post_arquivo(const std::string& caminho, const std::string& arquivo, const std::string& nome_arquivo,
                            const std::vector<std::pair<std::string, std::string>>& campos, std::function<void(bool, std::string)> fim)
{
    auto n = nuvem();
    const std::string token = n ? n->get_access_token() : "";
    if (!n || token.empty()) {
        fim(false, "Entre com a conta dos Mochileiros para imprimir na Mochila de Nerd.");
        return;
    }
    auto http = Http::post(n->get_cloud_service_host() + caminho);
    http.header("Authorization", "Bearer " + token).timeout_connect(10).timeout_max(600);
    for (const auto& kv : campos) http.form_add(kv.first, kv.second);
    http.form_add_file("arquivo", boost::filesystem::path(arquivo), nome_arquivo)
        .on_complete([fim](std::string body, unsigned) { wxGetApp().CallAfter([fim, body]() { fim(true, body); }); })
        .on_error([fim](std::string body, std::string, unsigned status) {
            const std::string m = motivo(status, body);
            wxGetApp().CallAfter([fim, m]() { fim(false, m); });
        })
        .perform();
}

std::string StudioMN::data_br(const std::string& iso)
{
    std::smatch m;
    if (std::regex_match(iso, m, std::regex(R"((\d{4})-(\d{2})-(\d{2}))"))) return m[3].str() + "/" + m[2].str() + "/" + m[1].str();
    return "";
}

std::string StudioMN::data_iso(const std::string& br)
{
    std::smatch m;
    if (std::regex_match(br, m, std::regex(R"(\s*(\d{1,2})/(\d{1,2})/(\d{4})\s*)"))) {
        std::string d = m[1].str(), mes = m[2].str();
        if (d.size() == 1) d = "0" + d;
        if (mes.size() == 1) mes = "0" + mes;
        return m[3].str() + "-" + mes + "-" + d;
    }
    return "";
}

// ---- 1.12.17: o erro de envio mandado ao portal -----------------------------------------------------------------

namespace {
// O fim do registro mais novo do Studio (data_dir()/log/debug_*), para a equipe ver o que aconteceu antes do erro.
std::string fim_do_registro()
{
    namespace fs = boost::filesystem;
    fs::path pasta = fs::path(data_dir()) / "log";
    boost::system::error_code ec;
    if (!fs::is_directory(pasta, ec)) return "";
    fs::path mais_novo;
    std::time_t quando = 0;
    for (fs::directory_iterator it(pasta, ec), fim; !ec && it != fim; it.increment(ec)) {
        const std::string n = it->path().filename().string();
        if (n.rfind("debug_", 0) != 0) continue;
        const std::time_t t = fs::last_write_time(it->path(), ec);
        if (!ec && t >= quando) { quando = t; mais_novo = it->path(); }
    }
    if (mais_novo.empty()) return "";
    boost::nowide::ifstream f(mais_novo.string(), std::ios::binary);
    if (!f) return "";
    f.seekg(0, std::ios::end);
    const std::streamoff tam = f.tellg();
    const std::streamoff ini = tam > 120000 ? tam - 120000 : 0;
    f.seekg(ini);
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return mais_novo.filename().string() + "\n" + s;
}
bool s_erro_aberto = false;
} // namespace

void StudioMN::oferecer_erro(const std::string& contexto, const std::string& mensagem, const std::string& impressora)
{
    if (s_erro_aberto || !wxGetApp().mainframe) return;
    s_erro_aberto = true;
    wxDialog dlg(wxGetApp().mainframe, wxID_ANY, tx("Não deu para imprimir"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX);
    dlg.SetBackgroundColour(*wxWHITE);
    const int b = dlg.FromDIP(18);
    auto* raiz = new wxBoxSizer(wxVERTICAL);
    auto* tit = new wxStaticText(&dlg, wxID_ANY, tx("Não deu para imprimir" + (impressora.empty() ? std::string() : " em " + impressora)));
    tit->SetFont(tit->GetFont().Bold().Scaled(1.25f));
    raiz->Add(tit, 0, wxALL, b);
    raiz->Add(new wxStaticLine(&dlg), 0, wxEXPAND | wxLEFT | wxRIGHT, b);
    auto* msg = new wxStaticText(&dlg, wxID_ANY, tx(mensagem));
    msg->SetFont(msg->GetFont().Bold());
    msg->Wrap(dlg.FromDIP(520));
    raiz->Add(msg, 0, wxLEFT | wxRIGHT | wxTOP, b);
    auto* exp = new wxStaticText(&dlg, wxID_ANY, tx("Mande este erro para a Mochila de Nerd: vai junto o registro do Studio deste computador, e a "
                                                    "equipe vê o que aconteceu sem precisar de print."));
    exp->SetForegroundColour(CINZA);
    exp->Wrap(dlg.FromDIP(520));
    raiz->Add(exp, 0, wxLEFT | wxRIGHT | wxTOP, b);
    auto* r = new wxStaticText(&dlg, wxID_ANY, tx("O que você estava fazendo? (se quiser contar)"));
    r->SetForegroundColour(CINZA);
    raiz->Add(r, 0, wxLEFT | wxRIGHT | wxTOP, b);
    auto* com = new wxTextCtrl(&dlg, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(dlg.FromDIP(520), dlg.FromDIP(60)), wxTE_MULTILINE);
    raiz->Add(com, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, b / 3);
    auto* estado = new wxStaticText(&dlg, wxID_ANY, wxEmptyString);
    estado->SetForegroundColour(LARANJA);
    raiz->Add(estado, 0, wxLEFT | wxRIGHT | wxTOP, b);
    raiz->Add(new wxStaticLine(&dlg), 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, b);
    auto* bts = new wxBoxSizer(wxHORIZONTAL);
    auto* mandar = new Button(&dlg, tx("Mandar o erro para o portal"));
    mandar->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
    auto* fechar = new Button(&dlg, tx("Fechar"));
    fechar->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
    bts->Add(mandar, 0, wxRIGHT, dlg.FromDIP(8));
    bts->Add(fechar, 0);
    raiz->Add(bts, 0, wxALL, b);
    dlg.SetSizerAndFit(raiz);
    dlg.CentreOnParent();
    fechar->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });
    wxWeakRef<wxDialog> eu(&dlg);
    mandar->Bind(wxEVT_BUTTON, [eu, mandar, estado, com, contexto, mensagem, impressora](wxCommandEvent&) {
        mandar->Enable(false);
        estado->SetLabel(tx("Mandando..."));
        json corpo = {{"contexto", contexto}, {"mensagem", mensagem}, {"impressora", impressora},
                      {"versao", GUI_App::studio_versao_na_tela()}, {"sistema", into_u8(wxGetOsDescription())},
                      {"comentario", into_u8(com->GetValue())}, {"registro", fim_do_registro()}};
        StudioMN::post_json("/api/v1/erros", corpo.dump(-1, ' ', false, json::error_handler_t::replace), [eu, mandar, estado](bool ok, std::string resp) {
            if (!eu) return;
            bool deu = false;
            std::string texto = resp;
            if (ok) {
                try { auto j = json::parse(resp); deu = j.value("ok", false); texto = texto_de(j, "texto"); } catch (...) { texto = "O portal não respondeu do jeito esperado."; }
            }
            if (deu) {
                MessageDialog m(eu.get(), tx(texto.empty() ? "Erro mandado ao portal." : texto), tx("Não deu para imprimir"), wxOK | wxICON_INFORMATION);
                m.ShowModal();
                eu->EndModal(wxID_OK);
                return;
            }
            estado->SetLabel(tx(texto.empty() ? "Não deu para mandar agora." : texto));
            mandar->Enable(true);
            eu->Layout();
            eu->Fit();
        });
    });
    wxGetApp().UpdateDlgDarkUI(&dlg);
    dlg.ShowModal();
    s_erro_aberto = false;
}

// ---- A aba "Pedidos na Mochila de Nerd" --------------------------------------------------------------------------

StudioPedidosMN::StudioPedidosMN(wxWindow* pai) : wxPanel(pai, wxID_ANY)
{
    s_aberta = this;
    SetBackgroundColour(*wxWHITE);
    auto* raiz = new wxBoxSizer(wxVERTICAL);
    auto* intro = new wxStaticText(this, wxID_ANY,
        tx("Pedidos para a Mochila de Nerd imprimir nas impressoras dela. Pelo Imprimir como Mochileiro > Imprimir na Mochila "
           "de Nerd, cada placa entra num pedido em montagem; quando terminar, toque em Enviar para orçamento."));
    intro->SetForegroundColour(CINZA);
    intro->Wrap(FromDIP(860));
    raiz->Add(intro, 0, wxALL, FromDIP(10));
    m_estado = new wxStaticText(this, wxID_ANY, wxEmptyString);
    m_estado->SetForegroundColour(LARANJA);
    raiz->Add(m_estado, 0, wxLEFT | wxRIGHT, FromDIP(10));

    auto* corpo = new wxBoxSizer(wxHORIZONTAL);
    m_lista = new wxListBox(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(280), FromDIP(360)));
    m_lista->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) {
        const int i = m_lista->GetSelection();
        m_escolhido = (i >= 0 && i < (int) m_ids.size()) ? m_ids[i] : 0;
        mostrar();
    });
    corpo->Add(m_lista, 0, wxEXPAND | wxRIGHT, FromDIP(12));
    m_detalhe = new wxScrolledWindow(this, wxID_ANY);
    m_detalhe->SetScrollRate(0, FromDIP(12));
    m_detalhe->SetBackgroundColour(*wxWHITE);
    m_det = new wxBoxSizer(wxVERTICAL);
    m_detalhe->SetSizer(m_det);
    corpo->Add(m_detalhe, 1, wxEXPAND);
    raiz->Add(corpo, 1, wxEXPAND | wxALL, FromDIP(10));
    SetSizer(raiz);

    Bind(wxEVT_SHOW, [this](wxShowEvent& e) {
        if (e.IsShown()) recarregar();
        e.Skip();
    });
}

StudioPedidosMN::~StudioPedidosMN()
{
    if (s_aberta == this) s_aberta = nullptr;
}

void StudioPedidosMN::avisar_que_mudou(int pedido)
{
    if (pedido) s_mostrar = pedido;
    if (s_aberta) s_aberta->recarregar();
}

void StudioPedidosMN::recarregar()
{
    if (m_buscando) return;
    m_buscando = true;
    if (m_ids.empty()) m_estado->SetLabel(tx("Buscando os pedidos..."));
    wxWeakRef<StudioPedidosMN> eu(this);
    StudioMN::get("/api/v1/mochila/pedidos", [eu](bool ok, std::string corpo) {
        if (!eu) return;
        eu->m_buscando = false;
        if (!ok) {
            eu->m_estado->SetLabel(tx(corpo));
            return;
        }
        eu->m_estado->SetLabel(wxEmptyString);
        eu->m_corpo = corpo;
        eu->encher();
    });
}

void StudioPedidosMN::encher()
{
    json j;
    try { j = json::parse(m_corpo); } catch (...) { j = json::object(); }
    if (!j.value("ok", false)) {
        m_estado->SetLabel(tx(texto_de(j, "texto").empty() ? "O portal não mandou os pedidos." : texto_de(j, "texto")));
        return;
    }
    if (s_mostrar) { m_escolhido = s_mostrar; s_mostrar = 0; }
    m_lista->Clear();
    m_ids.clear();
    int sel = -1;
    for (const auto& p : j.value("pedidos", json::array())) {
        const int id  = numero_de(p, "id");
        const int num = numero_de(p, "numero");
        const int n   = numero_de(p, "n_itens");
        std::string l = (num ? "Pedido " + std::to_string(num) : "Montagem " + std::to_string(id)) + " - " + texto_de(p, "situacao") +
                        " - " + std::to_string(n) + (n == 1 ? " item" : " itens");
        m_lista->Append(tx(l));
        if (id == m_escolhido) sel = (int) m_ids.size();
        m_ids.push_back(id);
    }
    if (m_ids.empty())
        m_estado->SetLabel(tx("Nenhum pedido ainda. Use Imprimir como Mochileiro > Imprimir na Mochila de Nerd."));
    if (sel < 0 && !m_ids.empty()) sel = 0;
    if (sel >= 0) {
        m_lista->SetSelection(sel);
        m_escolhido = m_ids[sel];
    } else
        m_escolhido = 0;
    mostrar();
}

void StudioPedidosMN::mostrar()
{
    m_detalhe->Freeze();
    m_det->Clear(false);
    m_detalhe->DestroyChildren();
    json j, p;
    try { j = json::parse(m_corpo); } catch (...) { j = json::object(); }
    std::vector<std::pair<int, std::string>> outros;   // os outros em montagem, para o "Mover"
    for (const auto& x : j.value("pedidos", json::array())) {
        if (numero_de(x, "id") == m_escolhido) p = x;
        else if (texto_de(x, "estado") == "montagem")
            outros.emplace_back(numero_de(x, "id"), "Montagem " + texto_de(x, "id") + " - " + texto_de(x, "n_itens") + " itens");
    }
    wxWindow* w = m_detalhe;
    if (!p.is_object()) {
        m_detalhe->Thaw();
        m_detalhe->Layout();
        return;
    }
    const bool montagem = texto_de(p, "estado") == "montagem";
    const int  pid      = numero_de(p, "id");
    const int  num      = numero_de(p, "numero");

    auto* topo = new wxBoxSizer(wxHORIZONTAL);
    auto* tit = new wxStaticText(w, wxID_ANY, tx(num ? "Pedido " + std::to_string(num) : "Pedido em montagem " + std::to_string(pid)));
    tit->SetFont(tit->GetFont().Bold().Scaled(1.3f));
    topo->Add(tit, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    auto* sit = new wxStaticText(w, wxID_ANY, tx("  " + texto_de(p, "situacao") + "  "));
    sit->SetBackgroundColour(montagem ? LARANJA : wxColour(124, 58, 237));
    sit->SetForegroundColour(*wxWHITE);
    topo->Add(sit, 0, wxALIGN_CENTER_VERTICAL);
    m_det->Add(topo, 0, wxBOTTOM, FromDIP(6));
    std::string resumo = texto_de(p, "criado_em") + " - " + texto_de(p, "pecas") + " peças";
    if (numero_de(p, "tempo_s")) resumo += " - " + tempo_curto(numero_de(p, "tempo_s")) + " de impressão";
    if (p.contains("gramas") && p["gramas"].is_number()) {
        char g[40];
        snprintf(g, sizeof(g), " - %.0f g", p["gramas"].get<double>());
        resumo += g;
    }
    if (numero_de(p, "total_cents") > 0) {
        char v[48];
        snprintf(v, sizeof(v), " - R$ %.2f", numero_de(p, "total_cents") / 100.0);
        std::string vv(v);
        std::replace(vv.begin(), vv.end(), '.', ',');
        resumo += vv;
    }
    auto* r = new wxStaticText(w, wxID_ANY, tx(resumo));
    r->SetForegroundColour(CINZA);
    m_det->Add(r, 0, wxBOTTOM, FromDIP(10));

    // Os itens
    for (const auto& it : p.value("itens", json::array())) {
        const int iid = numero_de(it, "id");
        m_det->Add(new wxStaticLine(w), 0, wxEXPAND | wxBOTTOM, FromDIP(6));
        auto* linha = new wxBoxSizer(wxHORIZONTAL);
        auto* esq = new wxBoxSizer(wxVERTICAL);
        auto* nome = new wxStaticText(w, wxID_ANY, tx(texto_de(it, "nome") + " - placa " + texto_de(it, "placa")));
        nome->SetFont(nome->GetFont().Bold());
        esq->Add(nome, 0);
        std::string cores;
        for (const auto& c : it.value("cores", json::array()))
            if (c.is_string()) cores += (cores.empty() ? "" : ", ") + c.get<std::string>();
        std::string sub = texto_de(it, "modelo");
        if (numero_de(it, "tempo_s")) sub += " - " + tempo_curto(numero_de(it, "tempo_s"));
        if (it.contains("gramas") && it["gramas"].is_number() && it["gramas"].get<double>() > 0) {
            char g[32];
            snprintf(g, sizeof(g), " - %.0f g", it["gramas"].get<double>());
            sub += g;
        }
        auto* s1 = new wxStaticText(w, wxID_ANY, tx(sub + "\nCores: " + (cores.empty() ? "as do arquivo" : cores) + "\nArquivo: " +
                                                    texto_de(it, "arquivo") +
                                                    (texto_de(it, "recado").empty() ? "" : "\nRecado: " + texto_de(it, "recado"))));
        s1->SetForegroundColour(CINZA);
        esq->Add(s1, 0, wxTOP, FromDIP(2));
        linha->Add(esq, 1, wxEXPAND);
        if (montagem) {
            auto* qtd = new wxSpinCtrl(w, wxID_ANY, texto_de(it, "quantidade"), wxDefaultPosition, wxSize(FromDIP(80), -1),
                                       wxSP_ARROW_KEYS, 1, 500, std::max(1, numero_de(it, "quantidade")));
            qtd->SetToolTip(tx("Quantidade"));
            qtd->Bind(wxEVT_SPINCTRL, [this, pid, iid, qtd](wxCommandEvent&) {
                acao(json({{"id", pid}, {"acao", "qtd"}, {"item", iid}, {"quantidade", qtd->GetValue()}}).dump(), false);
            });
            linha->Add(qtd, 0, wxALIGN_TOP | wxRIGHT, FromDIP(8));
            auto* mover = new Button(w, tx("Mover ▾"));
            mover->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
            mover->Bind(wxEVT_BUTTON, [this, pid, iid, outros, mover](wxCommandEvent&) {
                wxMenu menu;
                menu.Append(1, tx("Para um pedido novo"));
                for (size_t k = 0; k < outros.size(); ++k) menu.Append(100 + (int) k, tx("Para " + outros[k].second));
                const int esc = mover->GetPopupMenuSelectionFromUser(menu);
                if (esc == 1)
                    acao(json({{"id", pid}, {"acao", "mover"}, {"item", iid}, {"destino", "novo"}}).dump());
                else if (esc >= 100 && esc - 100 < (int) outros.size())
                    acao(json({{"id", pid}, {"acao", "mover"}, {"item", iid}, {"destino", std::to_string(outros[esc - 100].first)}}).dump());
            });
            linha->Add(mover, 0, wxALIGN_TOP | wxRIGHT, FromDIP(6));
            auto* tirar = new Button(w, tx("Tirar"));
            tirar->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
            tirar->Bind(wxEVT_BUTTON, [this, pid, iid](wxCommandEvent&) {
                MessageDialog dlg(this, tx("Tirar este item do pedido?"), tx("Pedidos na Mochila de Nerd"), wxYES_NO | wxICON_QUESTION);
                if (dlg.ShowModal() == wxID_YES) acao(json({{"id", pid}, {"acao", "tirar"}, {"item", iid}}).dump());
            });
            linha->Add(tirar, 0, wxALIGN_TOP);
        } else {
            auto* q = new wxStaticText(w, wxID_ANY, tx(texto_de(it, "quantidade") + " x"));
            q->SetFont(q->GetFont().Bold());
            linha->Add(q, 0, wxALIGN_TOP);
        }
        m_det->Add(linha, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
    }
    m_det->Add(new wxStaticLine(w), 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    if (montagem) {
        // Prazo, como receber e o recado: vão junto no Enviar para orçamento
        auto* g = new wxFlexGridSizer(2, FromDIP(6), FromDIP(10));
        g->AddGrowableCol(1);
        g->Add(new wxStaticText(w, wxID_ANY, tx("Precisa para")), 0, wxALIGN_CENTER_VERTICAL);
        auto* prazo = new wxTextCtrl(w, wxID_ANY, tx(StudioMN::data_br(texto_de(p, "prazo"))), wxDefaultPosition, wxSize(FromDIP(130), -1));
        prazo->SetHint(tx("DD/MM/AAAA"));
        g->Add(prazo, 0);
        g->Add(new wxStaticText(w, wxID_ANY, tx("Receber")), 0, wxALIGN_CENTER_VERTICAL);
        auto* receber = new wxChoice(w, wxID_ANY);
        receber->Append(tx("Retirar na loja"));
        receber->Append(tx("Receber no meu endereço"));
        receber->SetSelection(texto_de(p, "receber") == "entregar" ? 1 : 0);
        g->Add(receber, 0);
        g->Add(new wxStaticText(w, wxID_ANY, tx("Recado")), 0, wxALIGN_TOP | wxTOP, FromDIP(4));
        auto* recado = new wxTextCtrl(w, wxID_ANY, tx(texto_de(p, "recado")), wxDefaultPosition, wxSize(-1, FromDIP(60)), wxTE_MULTILINE);
        recado->SetHint(tx("Algo que a Mochila de Nerd precisa saber (acabamento, urgência...)"));
        g->Add(recado, 1, wxEXPAND);
        m_det->Add(g, 0, wxEXPAND | wxBOTTOM, FromDIP(12));

        auto* bts = new wxBoxSizer(wxHORIZONTAL);
        auto* enviar = new Button(w, tx("Enviar para orçamento"));
        enviar->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
        enviar->Enable(numero_de(p, "n_itens") > 0);
        enviar->Bind(wxEVT_BUTTON, [this, pid, prazo, receber, recado](wxCommandEvent&) {
            const std::string br = into_u8(prazo->GetValue());
            const std::string iso = StudioMN::data_iso(br);
            if (!br.empty() && iso.empty()) {
                MessageDialog dlg(this, tx("Escreva a data como DD/MM/AAAA, ou deixe em branco."), tx("Pedidos na Mochila de Nerd"), wxOK | wxICON_WARNING);
                dlg.ShowModal();
                return;
            }
            MessageDialog dlg(this, tx("Enviar este pedido para a Mochila de Nerd fazer o orçamento? Depois de enviado ele não muda mais "
                                       "por aqui: a Mochila responde com o preço e o prazo."),
                              tx("Pedidos na Mochila de Nerd"), wxYES_NO | wxICON_QUESTION);
            if (dlg.ShowModal() != wxID_YES) return;
            acao(json({{"id", pid}, {"acao", "enviar"}, {"prazo", iso}, {"receber", receber->GetSelection() == 1 ? "entregar" : "retirar"},
                       {"recado", into_u8(recado->GetValue())}}).dump());
        });
        bts->Add(enviar, 0, wxRIGHT, FromDIP(8));
        auto* guardar = new Button(w, tx("Guardar prazo e recado"));
        guardar->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
        guardar->Bind(wxEVT_BUTTON, [this, pid, prazo, receber, recado](wxCommandEvent&) {
            acao(json({{"id", pid}, {"acao", "dados"}, {"prazo", StudioMN::data_iso(into_u8(prazo->GetValue()))},
                       {"receber", receber->GetSelection() == 1 ? "entregar" : "retirar"}, {"recado", into_u8(recado->GetValue())}}).dump());
        });
        bts->Add(guardar, 0, wxRIGHT, FromDIP(8));
        auto* desistir = new Button(w, tx("Desistir do pedido"));
        desistir->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
        desistir->Bind(wxEVT_BUTTON, [this, pid](wxCommandEvent&) {
            MessageDialog dlg(this, tx("Desistir deste pedido em montagem? Os itens saem junto."), tx("Pedidos na Mochila de Nerd"),
                              wxYES_NO | wxICON_QUESTION);
            if (dlg.ShowModal() == wxID_YES) acao(json({{"id", pid}, {"acao", "desistir"}}).dump());
        });
        bts->Add(desistir, 0);
        m_det->Add(bts, 0, wxBOTTOM, FromDIP(8));
    } else {
        std::string info;
        if (!texto_de(p, "prazo").empty()) info += "Precisa para " + StudioMN::data_br(texto_de(p, "prazo")) + ". ";
        info += texto_de(p, "receber") == "entregar" ? "Receber no endereço." : "Retirar na loja.";
        if (!texto_de(p, "recado").empty()) info += "\nRecado: " + texto_de(p, "recado");
        auto* t = new wxStaticText(w, wxID_ANY, tx(info));
        t->SetForegroundColour(CINZA);
        m_det->Add(t, 0, wxBOTTOM, FromDIP(10));
        // 1.12.19 (Hugo, 22/12/2026: "Pode finalizar para eu testar esse fluxo"): o orçamento esperando o cliente
        // ganha Aprovar, Não aprovar e Tenho dúvida, os mesmos do Meus pedidos no portal.
        if (p.value("aprovar", false)) {
            const long long cents = p.value("total_cents", 0LL);
            char valor[64];
            snprintf(valor, sizeof(valor), "R$ %lld,%02lld", cents / 100, cents % 100);
            auto* orc = new wxStaticText(w, wxID_ANY, tx(std::string("Orçamento para aprovar: ") + valor));
            orc->SetFont(orc->GetFont().Bold().Scaled(1.15f));
            m_det->Add(orc, 0, wxBOTTOM, FromDIP(6));
            auto* bts_o = new wxBoxSizer(wxHORIZONTAL);
            auto* sim = new Button(w, tx("Aprovar o orçamento"));
            sim->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
            sim->Bind(wxEVT_BUTTON, [this, pid, valor_s = std::string(valor)](wxCommandEvent&) {
                MessageDialog dlg(this, tx("Aprovar o orçamento de " + valor_s + "? O pedido segue para o próximo passo."),
                                  tx("Pedidos na Mochila de Nerd"), wxYES_NO | wxICON_QUESTION);
                dlg.SetButtonLabel(wxID_YES, tx("Aprovar"));
                dlg.SetButtonLabel(wxID_NO, tx("Cancelar"));
                if (dlg.ShowModal() == wxID_YES) acao(json({{"id", pid}, {"acao", "aprovar"}}).dump());
            });
            bts_o->Add(sim, 0, wxRIGHT, FromDIP(8));
            auto* nao = new Button(w, tx("Não aprovar"));
            nao->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
            nao->Bind(wxEVT_BUTTON, [this, pid](wxCommandEvent&) {
                MessageDialog dlg(this, tx("Não aprovar o orçamento? O pedido fecha como Não aprovado."), tx("Pedidos na Mochila de Nerd"),
                                  wxYES_NO | wxICON_WARNING);
                dlg.SetButtonLabel(wxID_YES, tx("Não aprovar"));
                dlg.SetButtonLabel(wxID_NO, tx("Cancelar"));
                if (dlg.ShowModal() == wxID_YES) acao(json({{"id", pid}, {"acao", "nao_aprovar"}}).dump());
            });
            bts_o->Add(nao, 0, wxRIGHT, FromDIP(8));
            auto* duv = new Button(w, tx("Tenho dúvida"));
            duv->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
            duv->Bind(wxEVT_BUTTON, [this, pid](wxCommandEvent&) {
                wxTextEntryDialog dlg(this, tx("O que você quer saber sobre o orçamento?"), tx("Tenho dúvida"), wxEmptyString,
                                      wxOK | wxCANCEL | wxTE_MULTILINE);
                if (dlg.ShowModal() != wxID_OK) return;
                const std::string r = into_u8(dlg.GetValue());
                if (r.empty()) return;
                acao(json({{"id", pid}, {"acao", "duvida"}, {"recado", r}}).dump());
            });
            bts_o->Add(duv, 0);
            m_det->Add(bts_o, 0, wxBOTTOM, FromDIP(10));
        }
        const std::string link = texto_de(p, "link");
        if (!link.empty()) {
            auto* abrir = new Button(w, tx("Abrir no portal (Meus pedidos)"));
            abrir->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
            abrir->Bind(wxEVT_BUTTON, [link](wxCommandEvent&) { wxLaunchDefaultBrowser(tx(link)); });
            m_det->Add(abrir, 0);
        }
    }
    m_detalhe->Thaw();
    m_detalhe->FitInside();
    m_detalhe->Layout();
    Layout();
}

void StudioPedidosMN::acao(const std::string& corpo_json, bool recarregar_depois)
{
    wxWeakRef<StudioPedidosMN> eu(this);
    StudioMN::post_json("/api/v1/mochila/pedido", corpo_json, [eu, recarregar_depois](bool ok, std::string corpo) {
        std::string msg = corpo;
        bool deu = false;
        if (ok) {
            try {
                auto j = json::parse(corpo);
                deu = j.value("ok", false);
                msg = texto_de(j, "texto");
            } catch (...) { msg = "O portal não respondeu do jeito esperado."; }
        }
        if (!eu) return;
        if (!deu || msg.find("Pedido ") == 0 || msg.find("O item foi") == 0 || msg.find("Orçamento") == 0 ||
            msg.find("Recebemos") == 0 || msg.find("Sua dúvida") == 0) {
            MessageDialog dlg(eu, tx(msg.empty() ? "Pronto." : msg), tx("Pedidos na Mochila de Nerd"), wxOK | (deu ? wxICON_INFORMATION : wxICON_WARNING));
            dlg.ShowModal();
        }
        if (recarregar_depois || !deu) eu->recarregar();
    });
}

}} // namespace Slic3r::GUI
