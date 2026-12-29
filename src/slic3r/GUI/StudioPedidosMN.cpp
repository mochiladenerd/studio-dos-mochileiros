#include "StudioTema.hpp"
#include "StudioEscolha.hpp"
#include "StudioPedidosMN.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <memory>
#include <regex>

#include <wx/base64.h>
#include <wx/choice.h>
#include <wx/dcclient.h>
#include <wx/mstream.h>
#include <wx/statbmp.h>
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

// 1.12.26 (Hugo, 28/12/2026): as contas em nome de quem o pedido pode sair (a pessoal primeiro), vindas do portal.
std::vector<std::pair<int, std::string>> s_contas;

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
                            const std::vector<std::pair<std::string, std::string>>& campos, std::function<void(bool, std::string)> fim,
                            std::function<void(size_t, size_t)> progresso)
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
    if (progresso) {
        // De meio em meio segundo no máximo: a barra não precisa de mais e a tela não engasga
        auto ultimo = std::make_shared<std::chrono::steady_clock::time_point>();
        http.on_progress([progresso, ultimo](Http::Progress p, bool&) {
            const auto agora = std::chrono::steady_clock::now();
            if (p.ulnow < p.ultotal && agora - *ultimo < std::chrono::milliseconds(400)) return;
            *ultimo = agora;
            const size_t a = p.ulnow, t = p.ultotal;
            wxGetApp().CallAfter([progresso, a, t]() { progresso(a, t); });
        });
    }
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
    wxGetApp().UpdateDlgDarkUI(&dlg); studio_tema_vivo(&dlg);
    dlg.ShowModal();
    s_erro_aberto = false;
}

// ---- A aba "Pedidos na Mochila de Nerd" --------------------------------------------------------------------------
// 1.12.20 (Hugo, 22/12/2026: "poderia melhorar a exibição aqui, está passando da tela"): os pedidos em cartões, as
// placas do mesmo projeto num grupo, as cores em bolinhas, uma linha por placa e Mover/Tirar no menu ⋯ (tela 54).

namespace {

wxColour cor_hex(const std::string& h)
{
    unsigned r = 200, g = 200, b = 200;
    if (h.size() >= 7 && h[0] == '#') sscanf(h.c_str() + 1, "%02x%02x%02x", &r, &g, &b);
    return wxColour(r, g, b);
}

// Uma bolinha da cor do filamento; o código e o material aparecem ao parar o mouse
wxWindow* bolinha(wxWindow* pai, const std::string& hex, const std::string& dica)
{
    auto* w = new wxWindow(pai, wxID_ANY, wxDefaultPosition, pai->FromDIP(wxSize(14, 14)));
    w->SetBackgroundStyle(wxBG_STYLE_PAINT);
    const wxColour c = cor_hex(hex);
    w->Bind(wxEVT_PAINT, [w, c](wxPaintEvent&) {
        wxPaintDC dc(w);
        dc.SetBackground(wxBrush(w->GetParent()->GetBackgroundColour()));
        dc.Clear();
        dc.SetBrush(wxBrush(c));
        dc.SetPen(wxPen(wxColour(0, 0, 0, 60)));
        const wxSize t = w->GetClientSize();
        dc.DrawEllipse(1, 1, t.x - 2, t.y - 2);
    });
    w->SetToolTip(tx(dica.empty() ? hex : dica));
    return w;
}

// A miniatura da placa que vem do portal ("data:image/png;base64,..."); vazio vira um quadrado cinza
wxWindow* miniatura(wxWindow* pai, const std::string& data_url, int larg, int alt)
{
    const size_t v = data_url.find(',');
    if (v != std::string::npos) {
        wxMemoryBuffer buf = wxBase64Decode(data_url.c_str() + v + 1, data_url.size() - v - 1);
        if (buf.GetDataLen()) {
            wxMemoryInputStream in(buf.GetData(), buf.GetDataLen());
            wxImage img(in, wxBITMAP_TYPE_PNG);
            if (img.IsOk()) {
                const double esc = std::min(pai->FromDIP(larg) / (double) img.GetWidth(), pai->FromDIP(alt) / (double) img.GetHeight());
                img.Rescale(std::max(1, (int) (img.GetWidth() * esc)), std::max(1, (int) (img.GetHeight() * esc)), wxIMAGE_QUALITY_HIGH);
                auto* b = new wxStaticBitmap(pai, wxID_ANY, wxBitmap(img));
                b->SetMinSize(pai->FromDIP(wxSize(larg, alt)));
                return b;
            }
        }
    }
    auto* q = new wxPanel(pai, wxID_ANY, wxDefaultPosition, pai->FromDIP(wxSize(larg, alt)));
    q->SetBackgroundColour(wxColour(238, 240, 242));
    return q;
}

wxStaticText* texto_curto(wxWindow* pai, const std::string& s, const wxColour& cor = CINZA, float escala = 0.f)
{
    auto* t = new wxStaticText(pai, wxID_ANY, tx(s), wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    t->SetMinSize(wxSize(pai->FromDIP(40), -1));   // nunca empurra a largura: o que não cabe termina em "..."
    t->SetForegroundColour(cor);
    if (escala > 0.f) t->SetFont(t->GetFont().Scaled(escala));
    t->SetToolTip(tx(s));
    return t;
}

wxStaticText* selo(wxWindow* pai, const std::string& s, const wxColour& fundo)
{
    auto* t = new wxStaticText(pai, wxID_ANY, tx(" " + s + " "));
    t->SetBackgroundColour(fundo);
    t->SetForegroundColour(*wxWHITE);
    t->SetFont(t->GetFont().Scaled(0.9f));
    return t;
}

wxColour cor_da_situacao(const json& p)
{
    const std::string s = texto_de(p, "situacao");
    if (texto_de(p, "estado") == "montagem") return LARANJA;
    if (p.value("aprovar", false)) return wxColour(58, 123, 213);
    if (s.find("Pronto") == 0 || s == "Entregue") return wxColour(47, 138, 69);
    if (s == "Não aprovado" || s == "Cancelado") return wxColour(170, 70, 70);
    if (s == "Enviado") return wxColour(138, 143, 152);
    return wxColour(124, 58, 237);
}

bool pedido_em_aberto(const json& p)
{
    if (texto_de(p, "estado") == "montagem") return true;
    const std::string s = texto_de(p, "situacao");
    return numero_de(p, "numero") && s != "Entregue" && s != "Não aprovado" && s != "Cancelado";
}

std::string gramas_curto(double g)
{
    if (g <= 0) return "";
    char b[32];
    if (g >= 1000) snprintf(b, sizeof(b), "%.2f kg", g / 1000.0);
    else snprintf(b, sizeof(b), "%.0f g", g);
    std::string s(b);
    std::replace(s.begin(), s.end(), '.', ',');
    return s;
}

// "Projeto - placa 3" -> "Projeto": as placas do mesmo arquivo ficam num grupo só
std::string projeto_do_nome(const std::string& nome)
{
    return std::regex_replace(nome, std::regex(R"(\s*-\s*placa\s+\d+\s*$)", std::regex::icase), "");
}

} // namespace

StudioPedidosMN::StudioPedidosMN(wxWindow* pai) : wxPanel(pai, wxID_ANY)
{
    s_aberta = this;
    SetBackgroundColour(wxColour(243, 244, 246));
    auto* raiz = new wxBoxSizer(wxVERTICAL);
    m_estado = new wxStaticText(this, wxID_ANY, wxEmptyString);
    m_estado->SetForegroundColour(LARANJA);
    raiz->Add(m_estado, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

    auto* corpo = new wxBoxSizer(wxHORIZONTAL);
    m_cartoes = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(270), -1));
    m_cartoes->SetScrollRate(0, FromDIP(12));
    m_cartoes->SetBackgroundColour(*wxWHITE);
    m_cart = new wxBoxSizer(wxVERTICAL);
    m_cartoes->SetSizer(m_cart);
    corpo->Add(m_cartoes, 0, wxEXPAND | wxRIGHT, FromDIP(12));
    m_detalhe = new wxScrolledWindow(this, wxID_ANY);
    m_detalhe->SetScrollRate(0, FromDIP(12));
    m_detalhe->SetBackgroundColour(*wxWHITE);
    m_det = new wxBoxSizer(wxVERTICAL);
    auto* margem = new wxBoxSizer(wxVERTICAL);
    margem->Add(m_det, 1, wxEXPAND | wxALL, FromDIP(14));
    m_detalhe->SetSizer(margem);
    corpo->Add(m_detalhe, 1, wxEXPAND);
    raiz->Add(corpo, 1, wxEXPAND | wxALL, FromDIP(8));
    SetSizer(raiz);

    Bind(wxEVT_SHOW, [this](wxShowEvent& e) {
        if (e.IsShown()) recarregar();
        e.Skip();
    });
}

StudioPedidosMN::~StudioPedidosMN()
{
    if (s_aberta == this) s_aberta = nullptr;
    studio_tema_vivo(this);   // 1.12.23: tema escuro
}

void StudioPedidosMN::avisar_que_mudou(int pedido)
{
    if (pedido) s_mostrar = pedido;
    if (s_aberta) s_aberta->recarregar();
}

void StudioPedidosMN::recarregar() { recarregar({}); }

void StudioPedidosMN::recarregar(std::function<void()> fim)
{
    if (fim) m_depois.push_back(fim);
    if (m_buscando) return;
    m_buscando = true;
    if (m_ids.empty()) m_estado->SetLabel(tx("Buscando os pedidos..."));
    wxWeakRef<StudioPedidosMN> eu(this);
    StudioMN::get("/api/v1/mochila/pedidos", [eu](bool ok, std::string corpo) {
        if (!eu) return;
        eu->m_buscando = false;
        auto depois = std::move(eu->m_depois);
        eu->m_depois.clear();
        if (!ok)
            eu->m_estado->SetLabel(tx(corpo));
        else {
            eu->m_estado->SetLabel(wxEmptyString);
            eu->m_corpo = corpo;
            eu->encher();
        }
        for (auto& f : depois) if (f) f();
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
    s_contas.clear();
    for (const auto& c : j.value("contas", json::array()))
        if (numero_de(c, "id") > 0) s_contas.emplace_back(numero_de(c, "id"), texto_de(c, "nome"));
    if (s_mostrar) { m_escolhido = s_mostrar; s_mostrar = 0; }
    m_cartoes->Freeze();
    m_cart->Clear(false);
    m_cartoes->DestroyChildren();
    m_ids.clear();
    std::vector<json> abertos, enviados;
    for (const auto& p : j.value("pedidos", json::array())) {
        (pedido_em_aberto(p) ? abertos : enviados).push_back(p);
        m_ids.push_back(numero_de(p, "id"));
    }
    if (std::find(m_ids.begin(), m_ids.end(), m_escolhido) == m_ids.end())
        m_escolhido = abertos.empty() ? (enviados.empty() ? 0 : numero_de(enviados[0], "id")) : numero_de(abertos[0], "id");

    wxWindow* w = m_cartoes;
    auto titulo = [&](const std::string& s) {
        auto* t = new wxStaticText(w, wxID_ANY, tx(s));
        t->SetForegroundColour(wxColour(136, 136, 153));
        t->SetFont(t->GetFont().Scaled(0.9f));
        m_cart->Add(t, 0, wxLEFT | wxTOP | wxBOTTOM, FromDIP(8));
    };
    auto cartao = [&](const json& p) {
        const int  id  = numero_de(p, "id");
        const int  num = numero_de(p, "numero");
        const bool sel = id == m_escolhido;
        auto* c = new wxPanel(w, wxID_ANY);
        c->SetBackgroundColour(sel ? wxColour(255, 247, 239) : wxColour(250, 250, 251));
        auto* v = new wxBoxSizer(wxVERTICAL);
        auto* l1 = new wxBoxSizer(wxHORIZONTAL);
        auto* nome = new wxStaticText(c, wxID_ANY, tx(num ? "Pedido " + std::to_string(num) : "Montagem " + std::to_string(id)));
        nome->SetFont(nome->GetFont().Bold());
        l1->Add(nome, 1, wxALIGN_CENTER_VERTICAL);
        l1->Add(selo(c, texto_de(p, "situacao"), cor_da_situacao(p)), 0, wxALIGN_CENTER_VERTICAL);
        v->Add(l1, 0, wxEXPAND);
        const int n = numero_de(p, "n_itens");
        std::string sub = std::to_string(n) + (n == 1 ? " item" : " itens");
        if (numero_de(p, "tempo_s")) sub += " - " + tempo_curto(numero_de(p, "tempo_s"));
        if (texto_de(p, "situacao") == "Enviado" && !num) sub += " - enviado";
        v->Add(texto_curto(c, sub, CINZA, 0.9f), 0, wxEXPAND | wxTOP, FromDIP(2));
        auto* borda = new wxBoxSizer(wxVERTICAL);
        borda->Add(v, 0, wxEXPAND | wxALL, FromDIP(9));
        c->SetSizer(borda);
        c->SetCursor(wxCursor(wxCURSOR_HAND));
        auto clique = [this, id](wxMouseEvent&) {
            m_escolhido = id;
            CallAfter([this]() { encher(); });   // redesenha os cartões (o escolhido em laranja) e o detalhe
        };
        c->Bind(wxEVT_LEFT_UP, clique);
        for (wxWindow* f : c->GetChildren()) { f->Bind(wxEVT_LEFT_UP, clique); f->SetCursor(wxCursor(wxCURSOR_HAND)); }
        if (sel) {   // a borda laranja do escolhido
            auto* moldura = new wxPanel(w, wxID_ANY);
            moldura->SetBackgroundColour(wxColour(246, 210, 173));
            c->Reparent(moldura);
            auto* ms = new wxBoxSizer(wxVERTICAL);
            ms->Add(c, 0, wxEXPAND | wxALL, 1);
            moldura->SetSizer(ms);
            m_cart->Add(moldura, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));
        } else
            m_cart->Add(c, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));
    };
    if (!abertos.empty()) { titulo("Em aberto"); for (const auto& p : abertos) cartao(p); }
    if (!enviados.empty()) { titulo("Já enviados"); for (const auto& p : enviados) cartao(p); }
    m_cartoes->Thaw();
    m_cartoes->FitInside();
    m_cartoes->Layout();
    if (m_ids.empty())
        m_estado->SetLabel(tx("Nenhum pedido ainda. Use Imprimir como Mochileiro > Imprimir na Mochila de Nerd."));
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
    const json itens    = p.value("itens", json::array());

    // O alto: nome, situação e os botões principais
    auto* topo = new wxBoxSizer(wxHORIZONTAL);
    auto* tit = new wxStaticText(w, wxID_ANY, tx(num ? "Pedido " + std::to_string(num) : "Montagem " + std::to_string(pid)));
    tit->SetFont(tit->GetFont().Bold().Scaled(1.3f));
    topo->Add(tit, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    topo->Add(selo(w, texto_de(p, "situacao"), cor_da_situacao(p)), 0, wxALIGN_CENTER_VERTICAL);
    topo->AddStretchSpacer();
    m_det->Add(topo, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    // Os números do pedido
    double gramas = p.contains("gramas") && p["gramas"].is_number() ? p["gramas"].get<double>() : 0;
    auto* nums = new wxBoxSizer(wxHORIZONTAL);
    auto quadro = [&](const std::string& rot, const std::string& val) {
        auto* q = new wxPanel(w, wxID_ANY);
        q->SetBackgroundColour(wxColour(246, 247, 249));
        auto* v = new wxBoxSizer(wxVERTICAL);
        auto* r = new wxStaticText(q, wxID_ANY, tx(rot));
        r->SetForegroundColour(wxColour(136, 136, 153));
        r->SetFont(r->GetFont().Scaled(0.85f));
        auto* n = new wxStaticText(q, wxID_ANY, tx(val.empty() ? "-" : val));
        n->SetFont(n->GetFont().Bold().Scaled(1.15f));
        v->Add(r, 0);
        v->Add(n, 0);
        auto* b = new wxBoxSizer(wxVERTICAL);
        b->Add(v, 0, wxALL, FromDIP(7));
        q->SetSizer(b);
        nums->Add(q, 1, wxRIGHT, FromDIP(8));
    };
    quadro("Placas", std::to_string(itens.size()));
    quadro("Peças", texto_de(p, "pecas"));
    quadro("Impressão", tempo_curto(numero_de(p, "tempo_s")));
    quadro("Filamento", gramas_curto(gramas));
    const long long cents = p.value("total_cents", 0LL);
    if (cents > 0) {
        char v[48];
        snprintf(v, sizeof(v), "R$ %lld,%02lld", cents / 100, cents % 100);
        quadro("Orçamento", v);
    } else
        quadro("Aberto em", texto_de(p, "criado_em"));
    m_det->Add(nums, 0, wxEXPAND | wxBOTTOM, FromDIP(12));

    // As placas, agrupadas pelo projeto
    std::vector<std::string> ordem;
    std::map<std::string, std::vector<json>> grupos;
    for (const auto& it : itens) {
        const std::string g = projeto_do_nome(texto_de(it, "nome"));
        if (!grupos.count(g)) ordem.push_back(g);
        grupos[g].push_back(it);
    }
    auto* caixa = new wxPanel(w, wxID_ANY);
    caixa->SetBackgroundColour(wxColour(227, 229, 232));
    auto* cx = new wxBoxSizer(wxVERTICAL);
    for (const std::string& g : ordem) {
        const auto& lista = grupos[g];
        long t = 0;
        double gr = 0;
        std::vector<std::pair<std::string, std::string>> cores;   // as cores do arquivo, sem repetir
        for (const auto& it : lista) {
            t += (long) numero_de(it, "tempo_s") * std::max(1, numero_de(it, "quantidade"));
            if (it.contains("gramas") && it["gramas"].is_number()) gr += it["gramas"].get<double>() * std::max(1, numero_de(it, "quantidade"));
            for (const auto& c : it.value("cores_arquivo", json::array())) {
                const std::string h = texto_de(c, "cor");
                if (std::none_of(cores.begin(), cores.end(), [&](const auto& x) { return x.first == h; }))
                    cores.emplace_back(h, texto_de(c, "tipo") + " " + h);
            }
        }
        const bool fechado = m_fechados.count(g) > 0;
        auto* cab = new wxPanel(caixa, wxID_ANY);
        cab->SetBackgroundColour(wxColour(250, 251, 252));
        auto* ch = new wxBoxSizer(wxHORIZONTAL);
        auto* seta = new wxStaticText(cab, wxID_ANY, tx(fechado ? "▸" : "▾"));
        ch->Add(seta, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        auto* gn = new wxStaticText(cab, wxID_ANY, tx(g), wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        gn->SetMinSize(wxSize(FromDIP(60), -1));
        gn->SetFont(gn->GetFont().Bold());
        gn->SetToolTip(tx(g));
        ch->Add(gn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        std::string resumo = std::to_string(lista.size()) + (lista.size() == 1 ? " placa" : " placas");
        if (t) resumo += " - " + tempo_curto(t);
        if (gr > 0) resumo += " - " + gramas_curto(gr);
        auto* gs = new wxStaticText(cab, wxID_ANY, tx(resumo));
        gs->SetForegroundColour(CINZA);
        ch->Add(gs, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
        for (const auto& c : cores) ch->Add(bolinha(cab, c.first, c.second), 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(2));
        auto* chb = new wxBoxSizer(wxVERTICAL);
        chb->Add(ch, 0, wxEXPAND | wxALL, FromDIP(9));
        cab->SetSizer(chb);
        cab->SetCursor(wxCursor(wxCURSOR_HAND));
        auto alternar = [this, g](wxMouseEvent&) {
            if (m_fechados.count(g)) m_fechados.erase(g); else m_fechados.insert(g);
            CallAfter([this]() { mostrar(); });
        };
        cab->Bind(wxEVT_LEFT_UP, alternar);
        for (wxWindow* f : cab->GetChildren()) f->Bind(wxEVT_LEFT_UP, alternar);
        cx->Add(cab, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 1);
        if (fechado) continue;

        for (const auto& it : lista) {
            const int iid = numero_de(it, "id");
            auto* lin = new wxPanel(caixa, wxID_ANY);
            lin->SetBackgroundColour(*wxWHITE);
            auto* lh = new wxBoxSizer(wxHORIZONTAL);
            lh->Add(miniatura(lin, texto_de(it, "mini"), 46, 36), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
            auto* meio = new wxBoxSizer(wxVERTICAL);
            const std::string placa = texto_de(it, "placa");
            auto* pn = new wxStaticText(lin, wxID_ANY, tx(lista.size() > 1 || !placa.empty() ? "Placa " + placa : texto_de(it, "nome")));
            pn->SetFont(pn->GetFont().Bold());
            meio->Add(pn, 0);
            auto* l2 = new wxBoxSizer(wxHORIZONTAL);
            std::string sub = texto_de(it, "modelo");
            if (numero_de(it, "tempo_s")) sub += " - " + tempo_curto(numero_de(it, "tempo_s"));
            if (it.contains("gramas") && it["gramas"].is_number() && it["gramas"].get<double>() > 0)
                sub += " - " + gramas_curto(it["gramas"].get<double>());
            auto* st = new wxStaticText(lin, wxID_ANY, tx(sub));
            st->SetForegroundColour(CINZA);
            st->SetFont(st->GetFont().Scaled(0.92f));
            l2->Add(st, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
            for (const auto& c : it.value("cores_arquivo", json::array()))
                l2->Add(bolinha(lin, texto_de(c, "cor"), texto_de(c, "tipo") + " " + texto_de(c, "cor")), 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(2));
            l2->Add(texto_curto(lin, "📎 " + texto_de(it, "arquivo"), wxColour(153, 153, 170), 0.85f), 1, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(8));
            meio->Add(l2, 0, wxEXPAND | wxTOP, FromDIP(2));
            if (!texto_de(it, "recado").empty())
                meio->Add(texto_curto(lin, "Recado: " + texto_de(it, "recado"), CINZA, 0.9f), 0, wxEXPAND | wxTOP, FromDIP(2));
            lh->Add(meio, 1, wxALIGN_CENTER_VERTICAL);

            // As cores escolhidas no Studio, para o "Ver as cores desta placa"
            std::string cores_txt;
            for (const auto& c : it.value("cores", json::array()))
                if (c.is_string()) cores_txt += "• " + c.get<std::string>() + "\n";
            for (const auto& c : it.value("cores_arquivo", json::array()))
                if (cores_txt.find(texto_de(c, "cor")) == std::string::npos) cores_txt += "• " + texto_de(c, "tipo") + " " + texto_de(c, "cor") + " (do arquivo)\n";

            if (montagem) {
                auto* qtd = new wxSpinCtrl(lin, wxID_ANY, texto_de(it, "quantidade"), wxDefaultPosition, wxSize(FromDIP(70), -1),
                                           wxSP_ARROW_KEYS, 1, 500, std::max(1, numero_de(it, "quantidade")));
                qtd->SetToolTip(tx("Quantidade"));
                qtd->Bind(wxEVT_SPINCTRL, [this, pid, iid, qtd](wxCommandEvent&) {
                    acao(json({{"id", pid}, {"acao", "qtd"}, {"item", iid}, {"quantidade", qtd->GetValue()}}).dump(), false);
                });
                lh->Add(qtd, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));
            } else {
                auto* q = new wxStaticText(lin, wxID_ANY, tx(texto_de(it, "quantidade") + "x"));
                q->SetFont(q->GetFont().Bold());
                lh->Add(q, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));
            }
            auto* mais = new Button(lin, tx("⋯"));
            mais->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
            mais->SetToolTip(tx("Mais: cores, mover, tirar"));
            mais->Bind(wxEVT_BUTTON, [this, pid, iid, outros, mais, montagem, cores_txt](wxCommandEvent&) {
                wxMenu menu;
                menu.Append(1, tx("Ver as cores desta placa"));
                if (montagem) {
                    auto* sub = new wxMenu;
                    sub->Append(2, tx("Para um pedido novo"));
                    for (size_t k = 0; k < outros.size(); ++k) sub->Append(100 + (int) k, tx("Para " + outros[k].second));
                    menu.AppendSubMenu(sub, tx("Mover para outro pedido"));
                    menu.AppendSeparator();
                    menu.Append(3, tx("Tirar do pedido"));
                }
                const int esc = mais->GetPopupMenuSelectionFromUser(menu);
                if (esc == 1) {
                    MessageDialog dlg(this, tx(cores_txt.empty() ? "As cores do arquivo." : cores_txt), tx("Cores desta placa"), wxOK | wxICON_INFORMATION);
                    dlg.ShowModal();
                } else if (esc == 2)
                    acao(json({{"id", pid}, {"acao", "mover"}, {"item", iid}, {"destino", "novo"}}).dump());
                else if (esc >= 100 && esc - 100 < (int) outros.size())
                    acao(json({{"id", pid}, {"acao", "mover"}, {"item", iid}, {"destino", std::to_string(outros[esc - 100].first)}}).dump());
                else if (esc == 3) {
                    MessageDialog dlg(this, tx("Tirar esta placa do pedido?"), tx("Pedidos na Mochila de Nerd"), wxYES_NO | wxICON_QUESTION);
                    dlg.SetButtonLabel(wxID_YES, tx("Tirar"));
                    dlg.SetButtonLabel(wxID_NO, tx("Cancelar"));
                    if (dlg.ShowModal() == wxID_YES) acao(json({{"id", pid}, {"acao", "tirar"}, {"item", iid}}).dump());
                }
            });
            lh->Add(mais, 0, wxALIGN_CENTER_VERTICAL);
            auto* lb = new wxBoxSizer(wxVERTICAL);
            lb->Add(lh, 0, wxEXPAND | wxALL, FromDIP(8));
            lin->SetSizer(lb);
            cx->Add(lin, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 1);
        }
    }
    cx->AddSpacer(1);
    caixa->SetSizer(cx);
    m_det->Add(caixa, 0, wxEXPAND | wxBOTTOM, FromDIP(12));

    if (montagem) {
        // Prazo, como receber e o recado: vão junto no Enviar para orçamento
        auto* g = new wxFlexGridSizer(4, FromDIP(8), FromDIP(10));
        g->AddGrowableCol(1);
        g->AddGrowableCol(3);
        g->Add(new wxStaticText(w, wxID_ANY, tx("Precisa para")), 0, wxALIGN_CENTER_VERTICAL);
        auto* prazo = new wxTextCtrl(w, wxID_ANY, tx(StudioMN::data_br(texto_de(p, "prazo"))), wxDefaultPosition, wxSize(FromDIP(130), -1));
        prazo->SetHint(tx("DD/MM/AAAA ou sem pressa"));
        g->Add(prazo, 0, wxEXPAND);
        g->Add(new wxStaticText(w, wxID_ANY, tx("Receber")), 0, wxALIGN_CENTER_VERTICAL);
        auto* receber = new StudioEscolha(w, wxID_ANY);
        receber->Append(tx("Retirar na loja"));
        receber->Append(tx("Receber no meu endereço"));
        receber->SetSelection(texto_de(p, "receber") == "entregar" ? 1 : 0);
        g->Add(receber, 0, wxEXPAND);
        m_det->Add(g, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
        // Em nome de: só aparece para quem participa de mais de uma conta; já vem com a pessoal (a primeira)
        StudioEscolha* em_nome = nullptr;
        if (s_contas.size() > 1) {
            auto* ln = new wxBoxSizer(wxHORIZONTAL);
            ln->Add(new wxStaticText(w, wxID_ANY, tx("Em nome de")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            em_nome = new StudioEscolha(w, wxID_ANY);
            for (const auto& c : s_contas) em_nome->Append(tx(c.second));
            em_nome->SetSelection(0);
            ln->Add(em_nome, 1, wxEXPAND);
            m_det->Add(ln, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
        }
        auto* lr = new wxBoxSizer(wxHORIZONTAL);
        lr->Add(new wxStaticText(w, wxID_ANY, tx("Recado")), 0, wxALIGN_TOP | wxTOP | wxRIGHT, FromDIP(4));
        auto* recado = new wxTextCtrl(w, wxID_ANY, tx(texto_de(p, "recado")), wxDefaultPosition, wxSize(-1, FromDIP(50)), wxTE_MULTILINE);
        recado->SetHint(tx("Algum recado para a Mochila de Nerd? (acabamento, urgência...)"));
        lr->Add(recado, 1, wxEXPAND | wxLEFT, FromDIP(30));
        m_det->Add(lr, 0, wxEXPAND | wxBOTTOM, FromDIP(12));

        auto* bts = new wxBoxSizer(wxHORIZONTAL);
        auto* enviar = new Button(w, tx("Enviar para orçamento"));
        enviar->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
        enviar->Enable(numero_de(p, "n_itens") > 0);
        enviar->Bind(wxEVT_BUTTON, [this, pid, prazo, receber, recado, em_nome](wxCommandEvent&) {
            const std::string br = into_u8(prazo->GetValue());
            const std::string iso = StudioMN::data_iso(br);
            if (!br.empty() && iso.empty() && br.find("pressa") == std::string::npos) {
                MessageDialog dlg(this, tx("Escreva a data como DD/MM/AAAA, ou deixe em branco."), tx("Pedidos na Mochila de Nerd"), wxOK | wxICON_WARNING);
                dlg.ShowModal();
                return;
            }
            MessageDialog dlg(this, tx("Enviar este pedido para a Mochila de Nerd fazer o orçamento? Depois de enviado ele não muda mais "
                                       "por aqui: a Mochila responde com o preço e o prazo."),
                              tx("Pedidos na Mochila de Nerd"), wxYES_NO | wxICON_QUESTION);
            dlg.SetButtonLabel(wxID_YES, tx("Enviar"));
            dlg.SetButtonLabel(wxID_NO, tx("Cancelar"));
            if (dlg.ShowModal() != wxID_YES) return;
            json corpo = {{"id", pid}, {"acao", "enviar"}, {"prazo", iso}, {"receber", receber->GetSelection() == 1 ? "entregar" : "retirar"},
                          {"recado", into_u8(recado->GetValue())}};
            if (em_nome && em_nome->GetSelection() >= 0 && em_nome->GetSelection() < (int) s_contas.size())
                corpo["conta"] = s_contas[em_nome->GetSelection()].first;
            acao(corpo.dump());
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
            dlg.SetButtonLabel(wxID_YES, tx("Desistir"));
            dlg.SetButtonLabel(wxID_NO, tx("Cancelar"));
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
        // 1.12.19: o orçamento esperando o cliente ganha Aprovar, Não aprovar e Tenho dúvida, os mesmos do Meus pedidos
        if (p.value("aprovar", false)) {
            char valor[64];
            snprintf(valor, sizeof(valor), "R$ %lld,%02lld", cents / 100, cents % 100);
            auto* orc = new wxStaticText(w, wxID_ANY, tx(std::string("Orçamento para aprovar: ") + valor));
            orc->SetFont(orc->GetFont().Bold().Scaled(1.15f));
            m_det->Add(orc, 0, wxBOTTOM, FromDIP(4));
            auto* dica = new wxStaticText(w, wxID_ANY, tx("Para aprovar só parte das placas, abra no portal (Meus pedidos) e desmarque as que não quiser."));
            dica->SetForegroundColour(CINZA);
            m_det->Add(dica, 0, wxBOTTOM, FromDIP(6));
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
            abrir->SetStyle(p.value("aprovar", false) ? ButtonStyle::Regular : ButtonStyle::Confirm, ButtonType::Choice);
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
