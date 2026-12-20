#include "StudioMarcas.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <chrono>
#include <cmath>
#include <ctime>
#include <map>
#include <mutex>
#include <regex>
#include <thread>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/udp.hpp>
#include <boost/filesystem.hpp>
#include <boost/format.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/uuid/uuid.hpp>
#include <boost/uuid/uuid_generators.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include "GUI_App.hpp"
#include "StudioHoras.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Utils.hpp"
#include "libslic3r/miniz_extension.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "slic3r/Utils/Http.hpp"
#include "slic3r/Utils/PrintHost.hpp"
#include "slic3r/Utils/NetworkAgent.hpp"
#include "slic3r/Utils/CloudProvider.hpp"

namespace Slic3r { namespace GUI { namespace StudioMarcas {

using json = nlohmann::json;
namespace fs = boost::filesystem;

namespace {

std::mutex                 g_trava;          // o arquivo e a cópia da situação
std::vector<Impressora>    g_impressoras;
std::function<void()>      g_quando_mudar;
std::atomic<bool>          g_lendo{false};
std::map<std::string, json> g_cruas;         // chave ANYC -> impressora crua da nuvem (slots da ACE, estado)
std::map<std::string, std::pair<std::string, std::string>> g_ids; // chave ANYC -> (printer_id, project_id aberto)
std::map<std::string, std::pair<long long, std::string>> g_totais; // chave REDE -> (quando leu, texto das horas)

std::string agora_texto()
{
    std::time_t t = std::time(nullptr);
    char b[32];
    std::strftime(b, sizeof(b), "%d/%m/%Y %H:%M", std::localtime(&t));
    return b;
}

fs::path arquivo() { return fs::path(data_dir()) / "studio_marcas.json"; }

json ler_tudo()
{
    json j = json::object();
    boost::nowide::ifstream f(arquivo().string());
    if (f) {
        std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        j = json::parse(s, nullptr, false);
        if (!j.is_object()) j = json::object();
    }
    for (const char* k : {"anycubic", "rede", "bambu"})
        if (!j.contains(k) || !j[k].is_array()) j[k] = json::array();
    if (!j.contains("proximo") || !j["proximo"].is_number_integer()) j["proximo"] = 1;
    return j;
}

void gravar_tudo(const json& j)
{
    const fs::path p = arquivo();
    const fs::path tmp = p.string() + ".tmp";
    std::string texto;
    try { texto = j.dump(1, ' ', false, json::error_handler_t::replace); } catch (...) { return; }
    {
        boost::nowide::ofstream f(tmp.string());
        f << texto;
    }
    // 1.12.13: no Windows o rename por cima falha calado se o arquivo estiver aberto; aí as contas novas sumiam.
    boost::system::error_code ec;
    for (int i = 0; i < 5; ++i) {
        fs::rename(tmp, p, ec);
        if (!ec) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    fs::copy_file(tmp, p, fs::copy_options::overwrite_existing, ec);
    fs::remove(tmp, ec);
}

std::string s_de(const json& j, const char* k)
{
    if (!j.is_object() || !j.contains(k)) return "";
    const json& v = j[k];
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number_integer()) return std::to_string(v.get<long long>());
    if (v.is_number()) return std::to_string(v.get<double>());
    return "";
}

double n_de(const json& j, const char* k)
{
    if (!j.is_object() || !j.contains(k)) return 0;
    const json& v = j[k];
    if (v.is_number()) return v.get<double>();
    if (v.is_string()) {
        try { return std::stod(v.get<std::string>()); } catch (...) { return 0; }
    }
    return 0;
}

json json_do_texto(const json& v)
{
    if (v.is_object()) return v;
    if (v.is_string()) {
        json d = json::parse(v.get<std::string>(), nullptr, false);
        if (d.is_object()) return d;
    }
    return json::object();
}

void avisar_a_tela()
{
    std::function<void()> fn;
    {
        std::lock_guard<std::mutex> l(g_trava);
        fn = g_quando_mudar;
    }
    if (fn) wxGetApp().CallAfter(fn);
}

// ---------------------------------------------------------------- Anycubic
// O mesmo caminho do portal (server.py, "Anycubic pela nuvem", 01/12/2026): a Anycubic não publica API; cada pedido leva
// uma assinatura md5 (app id + hora + versão + segredo + nonce + app id) e o token da pessoa no XX-Token.
const char* ANY_API   = "https://cloud-universe.anycubic.com/p/p/workbench/api";
const char* ANY_LOGIN = "https://uc.makeronline.com";
const char* ANY_APP   = "f9b3528877c94d5c9c5af32245db46ef";
const char* ANY_SEG   = "0cf75926606049a3937f56b0373b99fb";

std::string md5_hex(const std::string& s)
{
    unsigned char d[EVP_MAX_MD_SIZE];
    unsigned int  n = 0;
    EVP_Digest(s.data(), s.size(), d, &n, EVP_md5(), nullptr);
    static const char* h = "0123456789abcdef";
    std::string out;
    for (unsigned int i = 0; i < n; ++i) {
        out += h[d[i] >> 4];
        out += h[d[i] & 15];
    }
    return out;
}

void cabecalhos(Http& h, const std::string& token)
{
    const std::string nonce = boost::uuids::to_string(boost::uuids::random_generator()());
    const std::string ts = std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                                              std::chrono::system_clock::now().time_since_epoch()).count());
    const std::string versao = "1.0.0";
    h.header("Xx-Device-Type", "web")
        .header("Xx-Is-Cn", "1")
        .header("Xx-Nonce", nonce)
        .header("Xx-Timestamp", ts)
        .header("Xx-Version", versao)
        .header("Xx-Signature", md5_hex(std::string(ANY_APP) + ts + versao + ANY_SEG + nonce + ANY_APP))
        .header("Content-Type", "application/json")
        .header("XX-LANGUAGE", "US")
        .header("Origin", "https://cloud-universe.anycubic.com");
    if (!token.empty()) h.header("XX-Token", token);
}

json any_pedir(const std::string& token, bool post, const std::string& caminho, const json* corpo, std::string& erro, long tempo = 12)
{
    erro.clear();
    json out;
    Http h = post ? Http::post(std::string(ANY_API) + caminho) : Http::get(std::string(ANY_API) + caminho);
    cabecalhos(h, token);
    if (corpo) h.set_post_body(corpo->dump());
    h.timeout_connect(8)
        .timeout_max(tempo)
        .on_complete([&](std::string body, unsigned) { out = json::parse(body, nullptr, false); })
        .on_error([&](std::string, std::string, unsigned st) {
            erro = st ? "a nuvem da Anycubic respondeu HTTP " + std::to_string(st) : "a nuvem da Anycubic não respondeu";
        })
        .perform_sync();
    if (!erro.empty()) return json();
    if (!out.is_object()) {
        erro = "a nuvem da Anycubic mandou uma resposta estranha (talvez em manutenção)";
        return json();
    }
    const long long code = out.contains("code") && out["code"].is_number() ? out["code"].get<long long>() : -1;
    if (code == 10001) erro = "o acesso venceu: entre de novo nessa conta";
    else if (code == 51002) erro = "a nuvem da Anycubic recusou a assinatura (ela pode ter mudado o jeito de conectar)";
    else if ((!out.contains("data") || out["data"].is_null()) && code != 1 && code != 200)
        erro = "a nuvem da Anycubic recusou: " + (s_de(out, "msg").empty() ? std::to_string(code) : s_de(out, "msg"));
    return out;
}

std::vector<json> any_lista(const json& d)
{
    std::vector<json> v;
    if (!d.is_object() || !d.contains("data")) return v;
    const json& x = d["data"];
    const json* lista = nullptr;
    if (x.is_array()) lista = &x;
    else if (x.is_object()) {
        for (const char* k : {"list", "data", "printers", "items"})
            if (x.contains(k) && x[k].is_array()) { lista = &x[k]; break; }
    }
    if (lista)
        for (const auto& i : *lista)
            if (i.is_object()) v.push_back(i);
    return v;
}

// Lê as impressoras de uma conta; o acesso vencido é trocado por um token novo uma vez (como o portal).
bool any_ler_conta(json& conta, std::vector<json>& impressoras, std::vector<json>& projetos, std::string& erro)
{
    std::string token = s_de(conta, "token");
    json d = any_pedir(token, false, "/work/printer/getPrinters", nullptr, erro);
    if (!erro.empty() && erro.find("venceu") != std::string::npos && !s_de(conta, "acesso").empty()) {
        json corpo = {{"device_type", "web"}, {"access_token", s_de(conta, "acesso")}};
        std::string e2;
        json n = any_pedir("", true, "/v3/public/loginWithAccessToken", &corpo, e2);
        const std::string novo = n.is_object() && n.contains("data") ? s_de(n["data"], "token") : "";
        if (!novo.empty()) {
            token = novo;
            conta["token"] = novo;
            d = any_pedir(token, false, "/work/printer/getPrinters", nullptr, erro);
        }
    }
    if (!erro.empty()) return false;
    impressoras = any_lista(d);
    std::string e3;
    projetos = any_lista(any_pedir(token, false, "/work/project/getProjects?limit=20&page=1", nullptr, e3));
    return true;
}

std::string cor_hex(const json& cor)
{
    if (!cor.is_array() || cor.size() < 3) return "";
    char b[8];
    std::snprintf(b, sizeof(b), "#%02X%02X%02X", std::clamp(int(n_de(json{{"v", cor[0]}}, "v")), 0, 255),
                  std::clamp(int(n_de(json{{"v", cor[1]}}, "v")), 0, 255), std::clamp(int(n_de(json{{"v", cor[2]}}, "v")), 0, 255));
    return b;
}

void ler_anycubic(std::vector<Impressora>& saida)
{
    json tudo;
    {
        std::lock_guard<std::mutex> l(g_trava);
        tudo = ler_tudo();
    }
    bool mudou = false;
    for (auto& conta : tudo["anycubic"]) {
        std::vector<json> brutas, projetos;
        std::string erro;
        const std::string token_antes = s_de(conta, "token");
        const bool ok = any_ler_conta(conta, brutas, projetos, erro);
        if (s_de(conta, "token") != token_antes || s_de(conta, "erro") != erro) {
            conta["erro"] = erro;
            mudou = true;
        }
        if (!ok) continue;
        std::map<std::string, json> do_projeto; // o mais novo de cada impressora
        for (const auto& pr : projetos) {
            const std::string pid = s_de(pr, "printer_id");
            if (!pid.empty() && !do_projeto.count(pid)) do_projeto[pid] = pr;
        }
        for (const auto& p : brutas) {
            const std::string pid = s_de(p, "id");
            if (pid.empty()) continue;
            Impressora im;
            im.chave  = "ANYC" + std::regex_replace(pid, std::regex("[^0-9A-Za-z]"), "");
            im.marca  = "Anycubic";
            im.nome   = s_de(p, "name").empty() ? s_de(p, "model") : s_de(p, "name");
            im.modelo = s_de(p, "model");
            im.de_onde = "Nuvem Anycubic - " + s_de(conta, "apelido");
            im.ao_vivo = true;
            im.pausa   = true;
            const json pr = do_projeto.count(pid) ? do_projeto[pid] : json::object();
            const bool online  = int(n_de(p, "device_status")) == 1;
            const bool ocupada = int(n_de(p, "is_printing")) == 2;
            const int  st      = int(n_de(pr, "print_status"));
            const bool pausada = int(n_de(pr, "pause")) != 0;
            if (!online) im.situacao = "desligada";
            else if (ocupada && pausada) im.situacao = "pausada";
            else if (ocupada) im.situacao = "imprimindo";
            else if (st == 2) im.situacao = "terminou";
            else im.situacao = "livre";
            if (ocupada) {
                im.progresso    = n_de(pr, "progress");
                im.restante_min = int(n_de(pr, "remain_time"));
                const json andamento = json_do_texto(pr.contains("device_message") ? pr["device_message"] : json());
                im.camada  = int(n_de(andamento, "curr_layer"));
                im.camadas = int(n_de(andamento, "total_layers"));
            }
            im.arquivo = s_de(pr, "gcode_name").empty() ? s_de(pr, "name") : s_de(pr, "gcode_name");
            if (p.contains("parameter") && p["parameter"].is_object()) {
                im.bico = n_de(p["parameter"], "curr_nozzle_temp");
                im.mesa = n_de(p["parameter"], "curr_hotbed_temp");
            }
            if (p.contains("multi_color_box") && p["multi_color_box"].is_array())
                for (const auto& caixa : p["multi_color_box"])
                    if (caixa.is_object() && caixa.contains("slots") && caixa["slots"].is_array())
                        for (const auto& sl : caixa["slots"])
                            if (sl.is_object() && !s_de(sl, "type").empty())
                                im.slots.push_back(s_de(sl, "type") + " " + cor_hex(sl.contains("color") ? sl["color"] : json()));
            {
                std::lock_guard<std::mutex> l(g_trava);
                g_cruas[im.chave] = p;
                g_ids[im.chave]   = {pid, ocupada ? s_de(pr, "id") : std::string()};
            }
            if (std::none_of(saida.begin(), saida.end(), [&](const Impressora& x) { return x.chave == im.chave; }))
                saida.push_back(im);
        }
    }
    if (mudou) {
        std::lock_guard<std::mutex> l(g_trava);
        json atual = ler_tudo();
        for (auto& c : atual["anycubic"])
            for (const auto& lida : tudo["anycubic"])
                if (s_de(c, "id") == s_de(lida, "id")) {
                    c["token"] = lida["token"];
                    c["erro"]  = lida.contains("erro") ? lida["erro"] : json("");
                }
        gravar_tudo(atual);
    }
}

// Cada cor do arquivo no slot da ACE de mesmo material e cor mais perto (o mesmo do portal, _anycubic_mapa_da_ace).
json mapa_da_ace(const json& impressora, const std::string& gcode)
{
    struct Slot { int indice; std::string tipo; int r, g, b; };
    std::vector<Slot> slots;
    if (impressora.contains("multi_color_box") && impressora["multi_color_box"].is_array())
        for (const auto& caixa : impressora["multi_color_box"]) {
            if (!caixa.is_object()) continue;
            const int id = int(n_de(caixa, "id"));
            const int base = 4 * std::max(0, id);
            if (caixa.contains("slots") && caixa["slots"].is_array())
                for (const auto& sl : caixa["slots"]) {
                    if (!sl.is_object() || s_de(sl, "type").empty() || !sl.contains("color") || !sl["color"].is_array() ||
                        sl["color"].size() < 3)
                        continue;
                    std::string t = s_de(sl, "type");
                    std::transform(t.begin(), t.end(), t.begin(), ::toupper);
                    slots.push_back({base + int(n_de(sl, "index")), t, int(n_de(json{{"v", sl["color"][0]}}, "v")),
                                     int(n_de(json{{"v", sl["color"][1]}}, "v")), int(n_de(json{{"v", sl["color"][2]}}, "v"))});
                }
        }
    if (slots.empty()) return json();
    // o cabeçalho e o fim do G-code do Orca trazem filament_type, filament_colour e filament used [g]
    std::string texto;
    {
        boost::nowide::ifstream f(gcode, std::ios::binary);
        if (!f) return json();
        f.seekg(0, std::ios::end);
        const std::streamoff tam = f.tellg();
        const std::streamoff pedaco = 400000;
        std::string a(size_t(std::min(tam, pedaco)), '\0');
        f.seekg(0);
        f.read(&a[0], a.size());
        texto = a;
        if (tam > pedaco) {
            std::string b(size_t(std::min(tam - pedaco, pedaco)), '\0');
            f.seekg(tam - std::streamoff(b.size()));
            f.read(&b[0], b.size());
            texto += "\n" + b;
        }
    }
    std::smatch m;
    std::vector<std::string> tipos, cores;
    std::vector<double> gramas;
    if (std::regex_search(texto, m, std::regex(R"(;\s*filament_type\s*=\s*([^\n]+))"))) {
        std::string s = m[1];
        size_t i = 0;
        while (i <= s.size()) {
            size_t j = s.find(';', i);
            if (j == std::string::npos) j = s.size();
            std::string t = s.substr(i, j - i);
            t.erase(0, t.find_first_not_of(" \r"));
            t.erase(t.find_last_not_of(" \r") + 1);
            tipos.push_back(t);
            i = j + 1;
        }
    }
    if (std::regex_search(texto, m, std::regex(R"(;\s*filament_colou?r\s*=\s*([^\n]+))"))) {
        std::string s = m[1];
        std::regex hexa("#([0-9A-Fa-f]{6})");
        for (auto it = std::sregex_iterator(s.begin(), s.end(), hexa); it != std::sregex_iterator(); ++it) cores.push_back((*it)[1]);
    }
    if (std::regex_search(texto, m, std::regex(R"(;\s*filament used \[g\]\s*=\s*([^\n]+))"))) {
        std::string s = m[1];
        std::regex num("[0-9.]+");
        for (auto it = std::sregex_iterator(s.begin(), s.end(), num); it != std::sregex_iterator(); ++it) {
            try { gramas.push_back(std::stod((*it).str())); } catch (...) { gramas.push_back(0); }
        }
    }
    json mapa = json::array();
    for (size_t i = 0; i < std::min(tipos.size(), cores.size()); ++i) {
        const double g = i < gramas.size() ? gramas[i] : 0;
        if (gramas.size() == tipos.size() && g <= 0) continue; // só as cores que o arquivo usa
        const int r = std::stoi(cores[i].substr(0, 2), nullptr, 16), gg = std::stoi(cores[i].substr(2, 2), nullptr, 16),
                  b = std::stoi(cores[i].substr(4, 2), nullptr, 16);
        std::string tipo = tipos[i];
        std::transform(tipo.begin(), tipo.end(), tipo.begin(), ::toupper);
        std::vector<Slot> mesmos;
        for (const auto& s : slots)
            if (s.tipo == tipo) mesmos.push_back(s);
        if (mesmos.empty()) mesmos = slots;
        const Slot* melhor = &mesmos[0];
        long melhor_d = -1;
        for (const auto& s : mesmos) {
            const long d = long(s.r - r) * (s.r - r) + long(s.g - gg) * (s.g - gg) + long(s.b - b) * (s.b - b);
            if (melhor_d < 0 || d < melhor_d) { melhor_d = d; melhor = &s; }
        }
        mapa.push_back({{"ams_color", {melhor->r, melhor->g, melhor->b}}, {"ams_index", melhor->indice},
                        {"filament_used", std::round(g * 100) / 100}, {"material_type", tipos[i]},
                        {"paint_color", {melhor->r, melhor->g, melhor->b}}, {"paint_index", int(i)}});
    }
    if (mapa.empty()) return json();
    return json{{"ams_box_mapping", mapa}, {"use_ams", true}};
}

bool any_conta_da_chave(const std::string& chave, json& conta, std::string& printer_id, std::string& project_id, json& crua)
{
    std::string conta_nome;
    {
        std::lock_guard<std::mutex> l(g_trava);
        if (!g_ids.count(chave)) return false;
        printer_id = g_ids[chave].first;
        project_id = g_ids[chave].second;
        crua       = g_cruas[chave];
        for (const auto& im : g_impressoras)
            if (im.chave == chave) conta_nome = im.de_onde;
        const json tudo = ler_tudo();
        for (const auto& c : tudo["anycubic"])
            if (conta_nome == "Nuvem Anycubic - " + s_de(c, "apelido")) { conta = c; return true; }
        if (!tudo["anycubic"].empty()) { conta = tudo["anycubic"][0]; return true; }
    }
    return false;
}

json id_json(const std::string& s)
{
    if (!s.empty() && std::all_of(s.begin(), s.end(), ::isdigit)) return json(std::stoll(s));
    return json(s);
}

bool any_mandar(const std::string& chave, const std::string& gcode, const std::string& nome_arquivo, std::string& texto)
{
    json conta, crua;
    std::string printer_id, project_id;
    if (!any_conta_da_chave(chave, conta, printer_id, project_id, crua)) {
        texto = "Essa impressora não está em nenhuma conta Anycubic ligada neste computador.";
        return false;
    }
    if (int(n_de(crua, "device_status")) != 1) { texto = "A impressora está desligada ou sem internet."; return false; }
    if (int(n_de(crua, "is_printing")) == 2) { texto = "A impressora já está imprimindo."; return false; }
    const std::string token = s_de(conta, "token");
    boost::system::error_code ec;
    const auto tam = fs::file_size(gcode, ec);
    if (ec || tam == 0) { texto = "O G-code da placa não saiu do arquivo."; return false; }
    std::string erro;
    json corpo = {{"size", tam}, {"name", nome_arquivo.substr(0, 120)}, {"is_temp_file", 1}};
    json d = any_pedir(token, true, "/v2/cloud_storage/lockStorageSpace", &corpo, erro, 30);
    const json trava = d.is_object() && d.contains("data") && d["data"].is_object() ? d["data"] : json::object();
    if (!erro.empty() || s_de(trava, "preSignUrl").empty() || s_de(trava, "id").empty()) {
        texto = "A nuvem da Anycubic não abriu espaço para o arquivo (" + (erro.empty() ? s_de(d, "msg") : erro) + ").";
        return false;
    }
    std::string subiu;
    Http::put(s_de(trava, "preSignUrl"))
        .header("Content-Type", "application/octet-stream")
        .set_put_body(fs::path(gcode))
        .timeout_connect(10)
        .timeout_max(600)
        .on_error([&](std::string, std::string e, unsigned st) {
            subiu = "o arquivo não subiu para a nuvem da Anycubic (" + (st ? "HTTP " + std::to_string(st) : e) + ")";
        })
        .perform_sync();
    std::string arquivo_id;
    if (subiu.empty()) {
        json c2 = {{"user_lock_space_id", trava["id"]}};
        json n = any_pedir(token, true, "/v2/profile/newUploadFile", &c2, erro, 30);
        arquivo_id = n.is_object() && n.contains("data") ? s_de(n["data"], "id") : "";
        if (arquivo_id.empty()) subiu = "a nuvem da Anycubic não registrou o arquivo (" + (erro.empty() ? s_de(n, "msg") : erro) + ")";
    }
    json c3 = {{"id", trava["id"]}, {"is_delete_cos", subiu.empty() ? 0 : 1}};
    std::string e3;
    any_pedir(token, true, "/v2/cloud_storage/unlockStorageSpace", &c3, e3, 30);
    if (!subiu.empty()) { texto = subiu + "."; return false; }
    json ams = mapa_da_ace(crua, gcode);
    json pedido = {{"order_id", 1}, {"printer_id", id_json(printer_id)}, {"project_id", 0},
                   {"data", {{"filetype", 0}, {"file_key", ""}, {"file_name", ""},
                             {"task_settings", {{"ai_detect", 0}, {"camera_timelapse", 0}}},
                             {"file_id", id_json(arquivo_id)}, {"hollow_param", nullptr}, {"is_delete_file", 1}, {"matrix", ""},
                             {"project_type", 1}, {"punching_param", nullptr}, {"slice_param", nullptr}, {"slice_size", nullptr},
                             {"template_id", 0}}},
                   {"ams_info", ams.is_null() ? json(nullptr) : ams}, {"settings", nullptr}};
    for (int vez = 0; vez < 30; ++vez) {
        any_pedir(token, true, "/work/operation/sendOrder", &pedido, erro, 20);
        // a nuvem ainda lendo o arquivo que acabou de subir: espera e tenta de novo
        if (!erro.empty() && std::regex_search(erro, std::regex("no slicer found|no file found", std::regex::icase))) {
            std::this_thread::sleep_for(std::chrono::seconds(3));
            continue;
        }
        break;
    }
    if (!erro.empty()) { texto = "O arquivo subiu, mas a Anycubic recusou imprimir (" + erro + ")."; return false; }
    texto = "Mandado pela nuvem da Anycubic" +
            (ams.is_null() ? std::string(".") : " (" + std::to_string(ams["ams_box_mapping"].size()) + " cor(es) na ACE).");
    return true;
}

bool any_comando(const std::string& chave, const std::string& acao, std::string& texto)
{
    json conta, crua;
    std::string printer_id, project_id;
    if (!any_conta_da_chave(chave, conta, printer_id, project_id, crua)) {
        texto = "Essa impressora não está em nenhuma conta Anycubic ligada.";
        return false;
    }
    if (project_id.empty()) { texto = "A impressora não está com nenhuma impressão aberta na nuvem da Anycubic."; return false; }
    const int ordem = acao == "pausar" ? 2 : acao == "continuar" ? 3 : 4;
    json corpo = {{"order_id", ordem}, {"printer_id", id_json(printer_id)}, {"project_id", id_json(project_id)},
                  {"data", nullptr}, {"ams_info", nullptr}, {"settings", nullptr}};
    std::string erro;
    any_pedir(s_de(conta, "token"), true, "/work/operation/sendOrder", &corpo, erro, 15);
    if (!erro.empty()) { texto = erro; return false; }
    texto = acao == "pausar" ? "Pausa enviada." : acao == "continuar" ? "Voltou a imprimir." : "Impressão parada.";
    return true;
}

// ---------------------------------------------------------------- Rede (Klipper/Moonraker e as outras)
std::string base_url(const std::string& endereco)
{
    std::string e = endereco;
    while (!e.empty() && e.back() == '/') e.pop_back();
    if (e.rfind("http://", 0) != 0 && e.rfind("https://", 0) != 0) e = "http://" + e;
    return e;
}

json rede_get(const NaRede& r, const std::string& caminho, std::string& erro, long tempo = 5)
{
    erro.clear();
    json out;
    Http h = Http::get(base_url(r.endereco) + caminho);
    if (!r.chave_api.empty()) h.header("X-Api-Key", r.chave_api);
    h.timeout_connect(3)
        .timeout_max(tempo)
        .on_complete([&](std::string body, unsigned) { out = json::parse(body, nullptr, false); })
        .on_error([&](std::string, std::string e, unsigned st) { erro = st ? "HTTP " + std::to_string(st) : "não respondeu"; })
        .perform_sync();
    if (erro.empty() && !out.is_object()) erro = "resposta estranha";
    return out;
}

NaRede rede_do_json(const json& j)
{
    NaRede r;
    r.id        = int(n_de(j, "id"));
    r.marca     = s_de(j, "marca");
    r.nome      = s_de(j, "nome");
    r.modelo    = s_de(j, "modelo");
    r.jeito     = s_de(j, "jeito");
    r.endereco  = s_de(j, "endereco");
    r.chave_api = s_de(j, "chave_api");
    r.usuario   = s_de(j, "usuario");
    r.senha     = s_de(j, "senha");
    return r;
}

std::string horas_texto(double segundos, long long trabalhos)
{
    const long long h = (long long)std::llround(segundos / 3600.0);
    std::string n = std::to_string(h);
    for (int i = int(n.size()) - 3; i > 0; i -= 3) n.insert(size_t(i), ".");
    return n + " h impressas - " + std::to_string(trabalhos) + (trabalhos == 1 ? " impressão" : " impressões");
}

void ler_rede(std::vector<Impressora>& saida)
{
    std::vector<NaRede> lista = na_rede();
    for (const auto& r : lista) {
        Impressora im;
        im.chave   = "REDE" + std::to_string(r.id);
        im.marca   = r.marca;
        im.nome    = r.nome.empty() ? r.marca : r.nome;
        im.modelo  = r.modelo;
        im.de_onde = (jeito_pela_nuvem(r.jeito) ? "Nuvem " : "Rede local - ") +
                     (jeito_pela_nuvem(r.jeito) ? texto_do_jeito(r.jeito) : r.endereco);
        im.situacao = "sem_leitura";
        if (r.jeito == "moonraker") {
            std::string erro;
            json d = rede_get(r, "/printer/objects/query?print_stats&virtual_sdcard&extruder&heater_bed&display_status", erro);
            im.ao_vivo = true;
            im.pausa   = true;
            if (!erro.empty() || !d.contains("result")) {
                im.situacao = "desligada";
            } else {
                const json st = d["result"].contains("status") ? d["result"]["status"] : json::object();
                const json ps = st.contains("print_stats") ? st["print_stats"] : json::object();
                const std::string estado = s_de(ps, "state");
                im.situacao = estado == "printing" ? "imprimindo" : estado == "paused" ? "pausada" : estado == "complete" ? "terminou"
                            : estado == "error" ? "erro" : "livre";
                im.arquivo = s_de(ps, "filename");
                double prog = st.contains("virtual_sdcard") ? n_de(st["virtual_sdcard"], "progress") : 0;
                if (prog <= 0 && st.contains("display_status")) prog = n_de(st["display_status"], "progress");
                if (im.situacao == "imprimindo" || im.situacao == "pausada") {
                    im.progresso = prog * 100;
                    const double dur = n_de(ps, "print_duration");
                    if (prog > 0.01) im.restante_min = int((dur / prog - dur) / 60);
                    if (ps.contains("info") && ps["info"].is_object()) {
                        im.camada  = int(n_de(ps["info"], "current_layer"));
                        im.camadas = int(n_de(ps["info"], "total_layer"));
                    }
                } else if (im.situacao == "terminou") {
                    im.progresso = 100;
                }
                if (st.contains("extruder")) im.bico = n_de(st["extruder"], "temperature");
                if (st.contains("heater_bed")) im.mesa = n_de(st["heater_bed"], "temperature");
                // horas: o total do próprio Klipper, lido a cada 10 minutos
                const long long agora = (long long)std::time(nullptr);
                std::string horas;
                {
                    std::lock_guard<std::mutex> l(g_trava);
                    if (g_totais.count(im.chave) && agora - g_totais[im.chave].first < 600) horas = g_totais[im.chave].second;
                }
                if (horas.empty()) {
                    json t = rede_get(r, "/server/history/totals", erro);
                    if (erro.empty() && t.contains("result") && t["result"].contains("job_totals")) {
                        const json jt = t["result"]["job_totals"];
                        horas = horas_texto(n_de(jt, "total_print_time"), (long long)n_de(jt, "total_jobs"));
                    } else {
                        horas = " ";
                    }
                    std::lock_guard<std::mutex> l(g_trava);
                    g_totais[im.chave] = {agora, horas};
                }
                if (horas != " ") {
                    im.horas = horas;
                    im.fonte_horas = "histórico do Klipper";
                }
            }
        }
        saida.push_back(im);
    }
}

// As ligações do Orca (PrintHost) pedem a configuração de uma impressora: montamos só as chaves que elas leem.
DynamicPrintConfig config_da_ligacao(const NaRede& r)
{
    DynamicPrintConfig c;
    PrintHostType tipo = htOctoPrint;
    if (r.jeito == "crealityprint") tipo = htCrealityPrint;
    else if (r.jeito == "flashforge") tipo = htFlashforge;
    else if (r.jeito == "elegoolink") tipo = htElegooLink;
    else if (r.jeito == "prusalink") tipo = htPrusaLink;
    else if (r.jeito == "prusaconnect") tipo = htPrusaConnect;
    else if (r.jeito == "obico") tipo = htObico;
    else if (r.jeito == "moonraker") tipo = htMoonraker;
    c.set_key_value("printer_technology", new ConfigOptionEnum<PrinterTechnology>(ptFFF));
    c.set_key_value("host_type", new ConfigOptionEnum<PrintHostType>(tipo));
    c.set_key_value("print_host", new ConfigOptionString(r.endereco));
    c.set_key_value("print_host_webui", new ConfigOptionString(""));
    c.set_key_value("printhost_apikey", new ConfigOptionString(r.chave_api));
    c.set_key_value("printhost_cafile", new ConfigOptionString(""));
    c.set_key_value("printhost_port", new ConfigOptionString(""));
    c.set_key_value("printhost_user", new ConfigOptionString(r.usuario));
    c.set_key_value("printhost_password", new ConfigOptionString(r.senha));
    c.set_key_value("printhost_ssl_ignore_revoke", new ConfigOptionBool(false));
    c.set_key_value("printhost_authorization_type",
                    new ConfigOptionEnum<AuthorizationType>(r.usuario.empty() ? atKeyPassword : atUserPassword));
    c.set_key_value("gcode_flavor", new ConfigOptionEnum<GCodeFlavor>(r.jeito == "moonraker" ? gcfKlipper : gcfMarlinLegacy));
    c.set_key_value("printer_model", new ConfigOptionString(r.modelo));
    return c;
}

bool rede_mandar(const NaRede& r, const std::string& gcode, const std::string& nome_arquivo, std::string& texto)
{
    if (r.jeito == "moonraker") {
        std::string erro;
        Http h = Http::post(base_url(r.endereco) + "/server/files/upload");
        if (!r.chave_api.empty()) h.header("X-Api-Key", r.chave_api);
        h.form_add("print", "true")
            .form_add_file("file", fs::path(gcode), nome_arquivo)
            .timeout_connect(5)
            .timeout_max(600)
            .on_error([&](std::string, std::string e, unsigned st) { erro = st ? "HTTP " + std::to_string(st) : e; })
            .perform_sync();
        if (!erro.empty()) { texto = "A impressora não aceitou o arquivo (" + erro + ")."; return false; }
        texto = "Mandado pela rede local e a impressão começou.";
        return true;
    }
    DynamicPrintConfig c = config_da_ligacao(r);
    std::unique_ptr<PrintHost> host(PrintHost::get_print_host(&c));
    if (!host) { texto = "Esse jeito de ligar ainda não manda arquivo."; return false; }
    PrintHostUpload envio;
    envio.source_path = fs::path(gcode);
    envio.upload_path = fs::path(nome_arquivo);
    envio.post_action = PrintHostPostUploadAction::StartPrint;
    std::string erro;
    const bool ok = host->upload(
        envio, [](Http::Progress, bool&) {}, [&](wxString e) { erro = e.ToUTF8().data(); }, [](wxString, wxString) {});
    if (!ok || !erro.empty()) {
        texto = "A impressora não aceitou o arquivo" + (erro.empty() ? std::string(".") : " (" + erro + ").");
        return false;
    }
    texto = jeito_pela_nuvem(r.jeito) ? "Mandado pela nuvem (" + texto_do_jeito(r.jeito) + ")." : "Mandado pela rede local.";
    return true;
}

} // namespace

// ---------------------------------------------------------------- públicas

std::vector<ContaAnycubic> contas_anycubic()
{
    std::vector<ContaAnycubic> v;
    std::lock_guard<std::mutex> l(g_trava);
    for (const auto& c : ler_tudo()["anycubic"]) {
        ContaAnycubic a;
        a.id = int(n_de(c, "id"));
        a.apelido = s_de(c, "apelido");
        a.email = s_de(c, "email");
        a.token = s_de(c, "token");
        a.acesso = s_de(c, "acesso");
        a.erro = s_de(c, "erro");
        a.ligada_em = s_de(c, "ligada_em");
        v.push_back(a);
    }
    return v;
}

bool anycubic_entrar(const std::string& email_cru, const std::string& senha, const std::string& apelido, std::string& texto)
{
    std::string email = email_cru;
    email.erase(0, email.find_first_not_of(" \t"));
    email.erase(email.find_last_not_of(" \t") + 1);
    if (email.find('@') == std::string::npos || senha.empty()) {
        texto = "Escreva o e-mail e a senha da conta Anycubic.";
        return false;
    }
    // O caminho do site da Anycubic: login (código) -> access_token -> token de uso.
    const std::string volta = "https://cloud-universe.anycubic.com/login";
    const std::string url = std::string(ANY_LOGIN) + "/api/login?clientId=672efcd4ec11a66c8513&responseType=code&redirectUri=" +
                            Http::url_encode(volta) + "&type=code&scope=read&state=mochila";
    json corpo = {{"application", "ac_web"}, {"organization", "anycubic"}, {"username", email}, {"password", senha},
                  {"autoSignin", true}, {"type", "code"}, {"signinMethod", "Password"}};
    json d;
    std::string erro;
    Http::post(url)
        .header("Content-Type", "application/json")
        .set_post_body(corpo.dump())
        .timeout_connect(8)
        .timeout_max(15)
        .on_complete([&](std::string body, unsigned) { d = json::parse(body, nullptr, false); })
        .on_error([&](std::string, std::string, unsigned) { erro = "x"; })
        .perform_sync();
    if (!erro.empty() || !d.is_object()) {
        texto = "O login da Anycubic não respondeu agora. Tente de novo em instantes.";
        return false;
    }
    if (s_de(d, "status") != "ok" || s_de(d, "data").empty()) {
        std::string msg = s_de(d, "msg"), baixo = msg;
        std::transform(baixo.begin(), baixo.end(), baixo.begin(), ::tolower);
        texto = (baixo.find("password") != std::string::npos || baixo.find("username") != std::string::npos)
                    ? "A Anycubic não aceitou esse e-mail e essa senha. Confira e tente de novo."
                    : "A Anycubic recusou o login" + (msg.empty() ? std::string(".") : ": " + msg);
        return false;
    }
    json t = any_pedir("", false, "/v3/public/getoauthToken?code=" + Http::url_encode(s_de(d, "data")), nullptr, erro);
    const std::string acesso = t.is_object() && t.contains("data") ? s_de(t["data"], "access_token") : "";
    if (acesso.empty()) { texto = "A Anycubic aceitou a senha, mas não entregou o acesso (" + erro + ")."; return false; }
    json c2 = {{"access_token", acesso}, {"device_type", "web"}};
    json u = any_pedir("", true, "/v3/public/loginWithAccessToken", &c2, erro);
    const std::string token = u.is_object() && u.contains("data") ? s_de(u["data"], "token") : "";
    if (token.empty()) { texto = "A Anycubic aceitou a senha, mas não abriu a sessão (" + erro + ")."; return false; }
    json lista = any_pedir(token, false, "/work/printer/getPrinters", nullptr, erro);
    if (!erro.empty()) { texto = "A conta entrou, mas a lista de impressoras não veio: " + erro; return false; }
    const size_t n = any_lista(lista).size();
    {
        std::lock_guard<std::mutex> l(g_trava);
        json tudo = ler_tudo();
        // a mesma conta de novo só troca o acesso
        json* existente = nullptr;
        for (auto& c : tudo["anycubic"])
            if (s_de(c, "email") == email) existente = &c;
        const int id = existente ? int(n_de(*existente, "id")) : int(tudo["proximo"].get<int>());
        json c = {{"id", id}, {"apelido", apelido.empty() ? email.substr(0, email.find('@')) : apelido}, {"email", email},
                  {"token", token}, {"acesso", acesso}, {"erro", ""}, {"ligada_em", agora_texto()}};
        if (existente) *existente = c;
        else {
            tudo["anycubic"].push_back(json(c));
            tudo["proximo"] = id + 1;
        }
        gravar_tudo(tudo);
    }
    texto = "Conta Anycubic ligada neste computador: " + std::to_string(n) + (n == 1 ? " impressora." : " impressoras.");
    atualizar_em_segundo_plano();
    return true;
}

void anycubic_sair(int id)
{
    {
        std::lock_guard<std::mutex> l(g_trava);
        json tudo = ler_tudo();
        json nova = json::array();
        for (const auto& c : tudo["anycubic"])
            if (int(n_de(c, "id")) != id) nova.push_back(c);
        tudo["anycubic"] = nova;
        gravar_tudo(tudo);
    }
    atualizar_em_segundo_plano();
}

const std::vector<Marca>& marcas()
{
    // O primeiro jeito de cada marca é o recomendado: a nuvem quando ela é aberta para programas de fora, senão a rede.
    static const std::vector<Marca> m = {
        {"Snapmaker", "U1, J1, Artisan", {{"moonraker", ""}, {"obico", ""}}},
        {"Creality", "K1, K1 Max, K2 Plus, Hi, Ender-3 V3", {{"crealityprint", ""}, {"moonraker", ""}, {"obico", ""}}},
        {"Flashforge", "AD5X, Adventurer 5M, 5M Pro", {{"flashforge", ""}}},
        {"Wondermaker", "ZR, ZR Ultra", {{"moonraker", ""}, {"obico", ""}}},
        {"Elegoo", "Centauri Carbon, Neptune 4", {{"elegoolink", ""}, {"moonraker", ""}}},
        {"Prusa", "MK4, MK4S, Core One, XL, Mini", {{"prusaconnect", ""}, {"prusalink", ""}}},
        {"Klipper / outra", "Qidi, Sovol, Voron, Ratrig e outras com Klipper", {{"moonraker", ""}, {"obico", ""}, {"octoprint", ""}}},
    };
    return m;
}

std::string texto_do_jeito(const std::string& j)
{
    if (j == "moonraker") return "Rede local (Klipper/Moonraker)";
    if (j == "crealityprint") return "Rede local (Creality)";
    if (j == "flashforge") return "Rede local (Flashforge)";
    if (j == "elegoolink") return "Rede local (Elegoo)";
    if (j == "prusalink") return "Rede local (PrusaLink)";
    if (j == "prusaconnect") return "Prusa Connect";
    if (j == "obico") return "Obico";
    if (j == "octoprint") return "Rede local (OctoPrint)";
    return j;
}

bool jeito_pela_nuvem(const std::string& j) { return j == "prusaconnect" || j == "obico"; }

std::vector<NaRede> na_rede()
{
    std::vector<NaRede> v;
    std::lock_guard<std::mutex> l(g_trava);
    for (const auto& j : ler_tudo()["rede"]) v.push_back(rede_do_json(j));
    return v;
}

void guardar_na_rede(NaRede r)
{
    {
        std::lock_guard<std::mutex> l(g_trava);
        json tudo = ler_tudo();
        if (r.id == 0) {
            r.id = tudo["proximo"].get<int>();
            tudo["proximo"] = r.id + 1;
        }
        json j = {{"id", r.id}, {"marca", r.marca}, {"nome", r.nome}, {"modelo", r.modelo}, {"jeito", r.jeito},
                  {"endereco", r.endereco}, {"chave_api", r.chave_api}, {"usuario", r.usuario}, {"senha", r.senha}};
        bool trocou = false;
        for (auto& x : tudo["rede"])
            if (int(n_de(x, "id")) == r.id) { x = j; trocou = true; }
        if (!trocou) tudo["rede"].push_back(j);
        gravar_tudo(tudo);
    }
    atualizar_em_segundo_plano();
}

void tirar_na_rede(int id)
{
    {
        std::lock_guard<std::mutex> l(g_trava);
        json tudo = ler_tudo();
        json nova = json::array();
        for (const auto& x : tudo["rede"])
            if (int(n_de(x, "id")) != id) nova.push_back(x);
        tudo["rede"] = nova;
        gravar_tudo(tudo);
    }
    atualizar_em_segundo_plano();
}

std::vector<std::string> procurar_na_rede(const std::function<void(int, int)>& andamento)
{
    // O IP deste computador: abrir um "socket" UDP para fora não manda nada, só diz por qual placa de rede sairia.
    std::string base;
    try {
        boost::asio::io_context io;
        boost::asio::ip::udp::socket s(io);
        s.connect(boost::asio::ip::udp::endpoint(boost::asio::ip::make_address("8.8.8.8"), 53));
        const std::string ip = s.local_endpoint().address().to_string();
        base = ip.substr(0, ip.rfind('.') + 1);
    } catch (...) {
        return {};
    }
    std::vector<std::string> achadas;
    std::mutex m;
    std::atomic<int> feito{0};
    const int total = 254;
    std::vector<std::thread> fios;
    for (int f = 0; f < 32; ++f)
        fios.emplace_back([&, f]() {
            for (int i = 1 + f; i <= total; i += 32) {
                const std::string ip = base + std::to_string(i);
                for (const char* porta : {"", ":7125"}) {
                    bool ok = false;
                    Http::get("http://" + ip + porta + "/server/info")
                        .timeout_connect(1)
                        .timeout_max(2)
                        .on_complete([&](std::string body, unsigned) { ok = body.find("klippy") != std::string::npos; })
                        .perform_sync();
                    if (ok) {
                        std::lock_guard<std::mutex> l(m);
                        achadas.push_back(ip + porta);
                        break;
                    }
                }
                ++feito;
            }
        });
    std::thread relatorio([&]() {
        while (feito < total) {
            if (andamento) andamento(feito.load(), total);
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
        }
    });
    for (auto& t : fios) t.join();
    relatorio.join();
    std::sort(achadas.begin(), achadas.end());
    return achadas;
}

bool testar(NaRede& r, std::string& texto)
{
    if (r.endereco.empty()) { texto = "Escreva o IP ou o endereço."; return false; }
    if (r.jeito == "moonraker") {
        std::string erro;
        json d = rede_get(r, "/server/info", erro, 4);
        if (!erro.empty() && r.endereco.find(':') == std::string::npos) {
            // a Snapmaker U1 responde na 80; a Wondermaker e as outras Klipper, na 7125
            NaRede outra = r;
            outra.endereco += ":7125";
            d = rede_get(outra, "/server/info", erro, 4);
            if (erro.empty()) r.endereco = outra.endereco;
        }
        if (!erro.empty()) { texto = "A impressora não respondeu em " + r.endereco + " (" + erro + ")."; return false; }
        texto = "Conectou: Klipper " + s_de(d.contains("result") ? d["result"] : json(), "klippy_state") + " em " + r.endereco + ".";
        return true;
    }
    DynamicPrintConfig c = config_da_ligacao(r);
    std::unique_ptr<PrintHost> host(PrintHost::get_print_host(&c));
    if (!host) { texto = "Esse jeito de ligar não existe."; return false; }
    if (!host->can_test()) { texto = "Esse jeito de ligar não tem teste: a prova é mandar o primeiro arquivo."; return true; }
    wxString msg;
    const bool ok = host->test(msg);
    texto = ok ? "Conectou." : "Não conectou: " + std::string(msg.ToUTF8().data());
    return ok;
}

std::vector<Impressora> impressoras()
{
    std::lock_guard<std::mutex> l(g_trava);
    return g_impressoras;
}

void quando_mudar(std::function<void()> fn)
{
    std::lock_guard<std::mutex> l(g_trava);
    g_quando_mudar = std::move(fn);
}

void atualizar_em_segundo_plano()
{
    if (g_lendo.exchange(true)) return;
    std::thread([]() {
        std::vector<Impressora> v;
        try {
            ler_anycubic(v);
            ler_rede(v);
            // 1.12.10: sem contador da marca, as horas são as contadas pelo Studio
            for (auto& im : v) {
                if (!im.horas.empty()) continue;
                if (im.ao_vivo && im.situacao != "desligada")
                    StudioHoras::viu(im.chave, im.situacao == "imprimindo" || im.situacao == "pausada");
                im.horas = StudioHoras::contadas(im.chave);
                if (!im.horas.empty())
                    im.fonte_horas = im.ao_vivo ? "contado pelo Studio" : "contado pelo Studio, pelo tempo previsto dos envios";
            }
        } catch (const std::exception& e) {
            BOOST_LOG_TRIVIAL(warning) << "StudioMarcas: " << e.what();
        }
        {
            std::lock_guard<std::mutex> l(g_trava);
            g_impressoras = v;
        }
        g_lendo = false;
        avisar_a_tela();
    }).detach();
}

std::string extrair_gcode(const std::string& arquivo_3mf, int placa)
{
    const fs::path destino = fs::temp_directory_path() / (boost::format("studio_placa_%1%_%2%.gcode") % placa %
                                                         std::chrono::steady_clock::now().time_since_epoch().count()).str();
    mz_zip_archive zip;
    mz_zip_zero_struct(&zip);
    if (!open_zip_reader(&zip, arquivo_3mf)) return "";
    int indice = mz_zip_reader_locate_file(&zip, (boost::format(GCODE_FILE_FORMAT) % placa).str().c_str(), nullptr, 0);
    if (indice < 0) {
        static const std::regex qualquer(R"(Metadata/plate_\d+\.gcode)");
        for (mz_uint i = 0, n = mz_zip_reader_get_num_files(&zip); i < n; ++i) {
            mz_zip_archive_file_stat st;
            if (mz_zip_reader_file_stat(&zip, i, &st) && std::regex_match(st.m_filename, qualquer)) { indice = int(i); break; }
        }
    }
    const bool ok = indice >= 0 && extract_zip_entry_to_file(&zip, mz_uint(indice), destino);
    close_zip_reader(&zip);
    return ok ? destino.string() : "";
}

bool mandar(const std::string& chave, const std::string& arquivo_3mf, int placa, const std::string& nome, std::string& texto)
{
    const std::string gcode = extrair_gcode(arquivo_3mf, placa);
    if (gcode.empty()) { texto = "O G-code da placa não saiu do arquivo da fila."; return false; }
    std::string nome_arquivo = nome.empty() ? "placa" : nome;
    nome_arquivo = std::regex_replace(nome_arquivo, std::regex(R"((\.gcode)?\.3mf$|\.gcode$)", std::regex::icase), "");
    nome_arquivo = std::regex_replace(nome_arquivo, std::regex(R"([\\/:*?"<>|]+)"), "_") + ".gcode";
    bool ok = false;
    if (chave.rfind("ANYC", 0) == 0) {
        ok = any_mandar(chave, gcode, nome_arquivo, texto);
    } else if (chave.rfind("REDE", 0) == 0) {
        const int id = std::atoi(chave.c_str() + 4);
        ok = false;
        texto = "Essa impressora não está mais cadastrada neste computador.";
        for (const auto& r : na_rede())
            if (r.id == id) ok = rede_mandar(r, gcode, nome_arquivo, texto);
    } else {
        texto = "Impressora desconhecida.";
    }
    boost::system::error_code ec;
    fs::remove(gcode, ec);
    atualizar_em_segundo_plano();
    return ok;
}

bool comando(const std::string& chave, const std::string& acao, std::string& texto)
{
    bool ok = false;
    if (chave.rfind("ANYC", 0) == 0) {
        ok = any_comando(chave, acao, texto);
    } else if (chave.rfind("REDE", 0) == 0) {
        const int id = std::atoi(chave.c_str() + 4);
        texto = "Essa impressora não aceita esse comando daqui.";
        for (const auto& r : na_rede()) {
            if (r.id != id || r.jeito != "moonraker") continue;
            const std::string rota = acao == "pausar" ? "pause" : acao == "continuar" ? "resume" : "cancel";
            std::string erro;
            Http h = Http::post(base_url(r.endereco) + "/printer/print/" + rota);
            if (!r.chave_api.empty()) h.header("X-Api-Key", r.chave_api);
            h.timeout_connect(3).timeout_max(8)
                .on_error([&](std::string, std::string e, unsigned st) { erro = st ? "HTTP " + std::to_string(st) : e; })
                .perform_sync();
            ok = erro.empty();
            texto = ok ? "Comando enviado." : "A impressora não aceitou (" + erro + ").";
        }
    }
    atualizar_em_segundo_plano();
    return ok;
}

// ---------------------------------------------------------------- Várias contas Bambu
// O plug-in da Bambu guarda só uma conta. A cada login guardamos o que ele devolve (build_login_info) e, para trocar,
// devolvemos esse login a ele. Se o plug-in não aceitar (acesso vencido), o Studio abre o login da Bambu de novo.

// 1.12.13: o plug-in às vezes não devolve o id da conta; aí o nome de usuário serve de identificação
static std::string uid_da_ativa(NetworkAgent* agente)
{
    if (!agente || !agente->is_user_login(BBL_CLOUD_PROVIDER)) return "";
    std::string uid = agente->get_user_id(BBL_CLOUD_PROVIDER);
    if (uid.empty()) uid = agente->get_user_name(BBL_CLOUD_PROVIDER);
    return uid;
}

std::vector<ContaBambu> contas_bambu()
{
    std::vector<ContaBambu> v;
    NetworkAgent* agente = wxGetApp().getAgent();
    const std::string ativa = uid_da_ativa(agente);
    std::lock_guard<std::mutex> l(g_trava);
    for (const auto& c : ler_tudo()["bambu"]) {
        ContaBambu b;
        b.uid = s_de(c, "uid");
        b.nome = s_de(c, "nome");
        b.apelido = s_de(c, "apelido");
        b.login = s_de(c, "login");
        b.ativa = !ativa.empty() && b.uid == ativa;
        v.push_back(b);
    }
    return v;
}

void bambu_guardar_a_ativa()
{
    NetworkAgent* agente = wxGetApp().getAgent();
    if (!agente || !agente->is_user_login(BBL_CLOUD_PROVIDER)) return;
    const std::string uid = uid_da_ativa(agente);
    if (uid.empty()) return;
    std::string nome = agente->get_user_nickname(BBL_CLOUD_PROVIDER);
    if (nome.empty()) nome = agente->get_user_name(BBL_CLOUD_PROVIDER);
    const std::string login = agente->build_login_info(BBL_CLOUD_PROVIDER);
    std::lock_guard<std::mutex> l(g_trava);
    json tudo = ler_tudo();
    bool achou = false, mudou = false;
    for (auto& c : tudo["bambu"])
        if (s_de(c, "uid") == uid) {
            achou = true;
            if (s_de(c, "nome") != nome) { c["nome"] = nome; mudou = true; }
            if (!login.empty() && s_de(c, "login") != login) { c["login"] = login; mudou = true; }
        }
    if (!achou) {
        tudo["bambu"].push_back(json{{"uid", uid}, {"nome", nome}, {"apelido", nome}, {"login", login}});
        mudou = true;
    }
    if (mudou) gravar_tudo(tudo);
}

bool bambu_usar(const std::string& uid, std::string& texto)
{
    NetworkAgent* agente = wxGetApp().getAgent();
    if (!agente) { texto = "O plug-in de rede da Bambu não está carregado."; return false; }
    std::string login, nome;
    for (const auto& c : contas_bambu())
        if (c.uid == uid) { login = c.login; nome = c.nome; }
    json j = json::parse(login, nullptr, false);
    if (j.is_object() && j.contains("data")) {
        json pedido = {{"command", "user_login"}, {"data", j["data"]}};
        agente->change_user(pedido.dump(), BBL_CLOUD_PROVIDER);
        if (agente->is_user_login(BBL_CLOUD_PROVIDER) && uid_da_ativa(agente) == uid) {
            wxGetApp().request_user_login(1, BBL_CLOUD_PROVIDER);
            texto = "Agora a conta ativa é " + nome + ".";
            return true;
        }
    }
    texto = "A Bambu pediu para entrar de novo na conta " + nome + ". O login da Bambu vai abrir: entre com essa conta.";
    return false;
}

void bambu_esquecer(const std::string& uid)
{
    std::lock_guard<std::mutex> l(g_trava);
    json tudo = ler_tudo();
    json nova = json::array();
    for (const auto& c : tudo["bambu"])
        if (s_de(c, "uid") != uid) nova.push_back(c);
    tudo["bambu"] = nova;
    gravar_tudo(tudo);
}

}}} // namespace Slic3r::GUI::StudioMarcas
